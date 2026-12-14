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
#define OP_SIDES        16      // enemy spawns told apart
#define OP_SIDE_NEAR    128     // a spawn this near another is the same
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
	signed char side;       // where the enemy spawned that round: index into op.side, -1 unknown
	byte        hurt;       // a fall in it fast enough to hurt (over ~520 u/s down)
	byte        role;       // openings: OPR_RUSH, OPR_HOLD, OPR_SNIPE (0 unknown) - op_rate_roles
	short       lad[2][3];  // openings: its ladders, the first frame on it, the last, the first off it on a floor (0 none) - op_tag_ladders
	short       climb_t;    // the frame its first climb takes off (a jump landing over 48 up), -1 none
} op_run_t;

enum { OPR_NONE, OPR_RUSH, OPR_HOLD, OPR_SNIPE };

static struct {
	char        map[MAX_QPATH];
	qboolean    loaded;
	op_run_t    *runs;
	int         count;      // openings first, then the flows' pieces
	int         nopen;
	int         *cell_key, *cell_head, *next;   // the pieces by where they start
	vec3_t      side[OP_SIDES];     // the enemy spawns the pieces were recorded with
	int         nsides;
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
	int     plan_j, plan_k, plan_tries;     // a climb of the piece's planned along his track: its landing frame (0 none), its takeoff's, searches run
	int     bad_until;      // a launch it could not make: pieces from there barred till then
	vec3_t  bad_at;         // where it stood
	float   kick_top;       // and the height it makes for
	int     role, role_t0;  // its role this round (OPR_*), and the round's LIGHTS frame
	int     view_src;       // VIEW temporary: 1 his, 2 heard, 3 plan, 4 approach, 5 fight
	int     resync;         // frames the piece's clock was set back, waiting for the bot (op_play)
	int     role_switch_at; // a rusher turning holder or the other way, then (0: not)
	int     push_checked, push_from;    // when it last weighed pushing, and since when it is (0: not)
	int     push_why;       // 1 more alive than them, 2 more near the foe than he has
	vec3_t  push_at;        // the foe's place it pushes on
	int     perch, perch_until, perch_rest; // the perch it walks to (-1 none), till when, and none again before
	int     ledge, ledge_until, ledge_rest; // the climb's landing node it goes up to, till when, none again before
	int     chain_roll;     // the hard jump the chain was rolled for (hard_at)
	qboolean commit;        // this sighting, in an opening: run it on
	int     roof, roof_node, roof_until, roof_rest, roof_look;  // roof mode (ROOF_*), its goal node, till when, none again before, next look for a peek
	vec3_t  roof_at;
	qboolean chain_on;
	vec3_t  ledge_at;
	int     lad, lad_until; // the opening's ladder it is on (1-2, 0 none), given up then
	int     lad_done;       // ladders of it behind the bot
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
	op.count = op.nopen = op.nsides = 0;
}

// the side a recorded enemy spawn stands for, added if new; -1 none
static int op_side_of(const short es[3], qboolean add)
{
	if (es[0] == -32768)
		return -1;
	vec3_t o = { es[0], es[1], es[2] };
	for (int i = 0; i < op.nsides; i++)
		if (Distance(o, op.side[i]) < OP_SIDE_NEAR)
			return i;
	if (!add || op.nsides >= OP_SIDES)
		return -1;
	VectorCopy(o, op.side[op.nsides]);
	return op.nsides++;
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
	if (fread(head, sizeof(head), 1, f) != 1 || (head[0] != 0x31574c46 && head[0] != 0x32574c46 && head[0] != 0x33574c46) || head[1] <= 0 || head[1] > 1000000 || head[2] < 2 || head[2] > 600) {
		fclose(f);
		return;
	}
	int n = head[1], frames = head[2];
	qboolean tagged = head[0] != 0x31574c46;    // FLW2: a weapon class byte before each piece
	qboolean sided = head[0] == 0x33574c46;     // FLW3: and the enemy's spawn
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
		short es[3] = { -32768, 0, 0 };
		if (tagged && fread(&wc, 1, 1, f) != 1)
			break;
		if (sided && fread(es, sizeof(es), 1, f) != 1)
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
		op.runs[idx].side = op_side_of(es, true);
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
		short es[3] = { -32768, 0, 0 };
		while (*p == ' ')
			p++;
		if (*p == 'e') {    // where the enemy spawned that round
			p++;
			for (int j = 0; j < 3; j++) {
				es[j] = (short)strtol(p, &e, 10);
				p = e;
			}
		}
		op.runs[op.count].side = op_side_of(es, true);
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

/*
 * Bursts at range, then cover. Players with an M4 or MP5 at a man 1000+
 * away fire a burst (6-7 shots at the median), and 2.3 s pass before the
 * next; 76-80% of them move 96 units or more in the 1.5 s after it - off
 * the line, to cover. The bots fired bursts of 3-4 with half a second
 * between, and stood more (55-74% moved). Past bot_burst_range (800) a
 * bot's automatic now fires a burst of 4-10 shots, then holds fire for
 * bot_burst_pause (1.5-3 s; 1-2 s under 1000) and takes the nearest cover
 * from him within 350 - a node it stands on (as high, 48 up or down)
 * with him out of sight from it - or, with none, steps sideways off the
 * line. A man closer than 500 ends it: that is a fight.
 */
static struct { int shots, len, hold_until, cover_until; vec3_t cover; qboolean has_cover; float side;
	int sight_from, sight_last, closein_until; float sight_d; int last_shot, next_ok; } burst[MAX_CLIENTS + 1];

/*
 * A glimpse far off: a man in sight past bot_glimpse_range (1000) gets a
 * short first burst (2-4 shots; a quarter of the time 10) - and if he was in sight under
 * bot_glimpse_time (1.5 s) and gone, the bot goes after him for 8 s, to
 * fight him close (fl_choose hunts, whatever the role) - not the sniper
 * rifle, whose fight that is, nor on a roof (its rules hold there)
 */
static qboolean roof_on(edict_t *self);
static int shy_of(edict_t *self);
static qboolean glimpse_closein(edict_t *self, int me)
{
	float gr = gi.cvar("bot_glimpse_range", "1000", 0)->value;
	if (!self->bot.see_enemies && shy_of(self))
		return true;        // after the sniper it would not fight from afar
	if (gr <= 0 || self->bot.see_enemies)
		return false;
	if (level.framenum < burst[me].closein_until && level.framenum >= burst[me].closein_until - 8 * HZ)
		return true;
	if (!burst[me].sight_last || level.framenum < burst[me].sight_last || level.framenum - burst[me].sight_last > 3 * HZ ||
		burst[me].sight_last - burst[me].sight_from >= gi.cvar("bot_glimpse_time", "1.5", 0)->value * HZ || burst[me].sight_d < gr ||
		(self->client->weapon && self->client->weapon->typeNum == SNIPER_NUM) || roof_on(self))
		return false;
	burst[me].closein_until = level.framenum + 8 * HZ;
	if (getenv("DN_SEE"))   // GLIMPSE temporary
		gi.dprintf("GLIMPSE %d c%d d %.0f seen %.1f s: after him\n", (int)level.framenum, me, burst[me].sight_d, (burst[me].sight_last - burst[me].sight_from) / (float)HZ);
	burst[me].sight_last = 0;
	return true;
}

static qboolean cover_find(edict_t *self, const vec3_t at, vec3_t out)
{
	vec3_t p = { at[0], at[1], at[2] + 16 };
	float bd = 1e9f;
	qboolean found = false;
	for (int n = 0; n < numnodes; n++) {
		if (fabsf(nodes[n].origin[2] - self->s.origin[2]) > 48)
			continue;
		float d = Distance(nodes[n].origin, self->s.origin);
		if (d < 64 || d > 350 || d >= bd)
			continue;
		vec3_t eye = { nodes[n].origin[0], nodes[n].origin[1], nodes[n].origin[2] + 22 };
		if (gi.trace(eye, NULL, NULL, p, NULL, MASK_SOLID).fraction == 1)
			continue;       // in his sight
		// the way there straight and with floor (no cover over a drop)
		trace_t tr = gi.trace(self->s.origin, self->mins, self->maxs, nodes[n].origin, self, MASK_PLAYERSOLID);
		if (tr.fraction < 0.9f)
			continue;
		bd = d;
		VectorCopy(nodes[n].origin, out);
		found = true;
	}
	return found;
}

/*
 * Shot at: off the spot. In the second after a shot past them players
 * have moved a median 143 units, 7% still within 32, crouched 26% of it
 * (20% when the shooter is gone behind cover again); the bots 63 units,
 * 24% and 66% (74%) - a sniper stepped out, fired, stepped back and found
 * the bot crouched where it was (12 Dec 2026). With the chance
 * "bot_undershot" (1) x (0.5 + 0.04 a skill point) a shot along a line
 * within a body of the bot sends it, a reaction later, to cover from the
 * shooter (cover_find) or sideways off his line for 0.8-1.4 s, upright,
 * its aim left where it is. Not an M4 or MP5 bot with the shooter in
 * sight and no sniper: that is its fight, crouched.
 *
 * Hit by a man it does not see: round to him ("bot_hurtturn", 1), and no
 * recorded piece played on with its back to him.
 */
static struct {
	int     from, until;        // the dodge, in frames
	qboolean has_cover;
	vec3_t  cover, dir;         // where to, or which way
	int     by;                 // the shooter
	int     hp, hurt_at, hurt_by;   // the last hit of 8 and more
} dodge[MAX_CLIENTS + 1];
static int dodge_fire_from[MAX_CLIENTS + 1], dodge_fire_seen[MAX_CLIENTS + 1];  // when a trigger was pulled
static qboolean cover_find(edict_t *self, const vec3_t at, vec3_t out);
static qboolean pl_sees(const vec3_t from, const vec3_t to);

static qboolean dodge_on(edict_t *self)
{
	int me = self - g_edicts;
	return me >= 1 && me <= MAX_CLIENTS && level.framenum >= dodge[me].from && level.framenum < dodge[me].until &&
		dodge[me].until - level.framenum < 3 * HZ;
}

// hit lately by a man it does not see: his number, 0 none
static int hurt_by_unseen(edict_t *self)
{
	int me = self - g_edicts;
	if (me < 1 || me > MAX_CLIENTS || self->bot.see_enemies || !dodge[me].hurt_at || gi.cvar("bot_hurtturn", "1", 0)->value <= 0)
		return 0;
	int age = level.framenum - dodge[me].hurt_at, him = dodge[me].hurt_by;
	if (age < 2 || age > 3 * HZ / 2 || him < 1 || him > MAX_CLIENTS)
		return 0;           // (0.2 s: a reaction)
	edict_t *e = g_edicts + him;
	return e->inuse && e->client && IS_ALIVE(e) ? him : 0;
}

qboolean BOTLIB_HurtTurn(edict_t *self)
{
	return hurt_by_unseen(self) != 0;
}

static void dodge_start(edict_t *self, int me, edict_t *e)
{
	vec3_t eye = { self->s.origin[0], self->s.origin[1], self->s.origin[2] + self->viewheight };
	vec3_t to = { e->s.origin[0] - eye[0], e->s.origin[1] - eye[1], 0 };
	VectorNormalize(to);
	dodge[me].by = e - g_edicts;
	dodge[me].from = level.framenum + 2;
	dodge[me].until = dodge[me].from + (int)((0.8f + 0.6f * random()) * HZ);
	dodge[me].has_cover = cover_find(self, e->s.origin, dodge[me].cover);
	// sideways: the side with the more room
	float room[2];
	for (int s = 0; s < 2; s++) {
		vec3_t d = { s ? to[1] : -to[1], s ? -to[0] : to[0], 0 }, end;
		VectorMA(self->s.origin, 160, d, end);
		room[s] = gi.trace(self->s.origin, self->mins, self->maxs, end, self, MASK_PLAYERSOLID).fraction + 0.2f * random();
	}
	int s = room[1] > room[0];
	VectorSet(dodge[me].dir, s ? to[1] : -to[1], s ? -to[0] : to[0], 0);
	if (getenv("DN_SEE"))   // DODGE temporary
		gi.dprintf("DODGE %d c%d c%d see %d cover %d dist %.0f\n", (int)level.framenum, me, dodge[me].by, self->bot.see_enemies, dodge[me].has_cover, Distance(self->s.origin, e->s.origin));
}

// once a think: who fired at it, and was it hit
static void dodge_tick(edict_t *self, int me)
{
	int drop = dodge[me].hp - self->health;
	dodge[me].hp = self->health;
	edict_t *a = self->client->attacker;
	qboolean hit = drop >= 8 && a && a->client && a != self && a->inuse && !OnSameTeam(self, a);     // (less is bleeding)
	if (hit) {
		dodge[me].hurt_at = level.framenum;
		dodge[me].hurt_by = a - g_edicts;
	}
	float p = gi.cvar("bot_undershot", "1", 0)->value * (0.5f + 0.04f * BOTLIB_SkillLevel(self));
	if (p <= 0 || (level.framenum < dodge[me].until + HZ / 2 && level.framenum >= dodge[me].from - 2))
		return;
	const char *ab = getenv("DN_DODGE");   // A/B temporary: only this team
	if (ab && self->client->resp.team != atoi(ab))
		return;
	int mine = self->client->weapon ? self->client->weapon->typeNum : 0;
	for (int c = 1; c <= game.maxclients && c <= MAX_CLIENTS; c++) {
		edict_t *e = g_edicts + c;
		if (e == self || !e->inuse || !e->client || !IS_ALIVE(e) || e->solid == SOLID_NOT || OnSameTeam(self, e) || !e->client->weapon)
			continue;
		qboolean firing = e->client->weaponstate == WEAPON_FIRING || e->client->weaponstate == WEAPON_BURSTING;
		if (!firing)
			continue;
		if (dodge_fire_seen[c] < level.framenum - 1 || dodge_fire_seen[c] > level.framenum)
			dodge_fire_from[c] = level.framenum;
		dodge_fire_seen[c] = level.framenum;
		int tn = e->client->weapon->typeNum;
		if (tn == KNIFE_NUM || tn == GRENADE_NUM)
			continue;
		// the shot's own frame (the rest of FIRING is the gun's working),
		// but for the automatics
		if (level.framenum - dodge_fire_from[c] > 1 && tn != M4_NUM && tn != MP5_NUM)
			continue;
		if (self->bot.see_enemies && (mine == M4_NUM || mine == MP5_NUM) && tn != SNIPER_NUM)
			continue;
		vec3_t eye = { e->s.origin[0], e->s.origin[1], e->s.origin[2] + e->viewheight }, to, fwd;
		VectorSubtract(self->s.origin, eye, to);
		float d = VectorNormalize(to);
		AngleVectors(e->client->v_angle, fwd, NULL, NULL);
		if (DotProduct(fwd, to) < cosf(max(DEG2RAD(3), atanf(40 / max(d, 40.0f)))))
			continue;
		vec3_t at = { self->s.origin[0], self->s.origin[1], self->s.origin[2] + 8 };
		if (!(hit && a == e) && gi.trace(eye, NULL, NULL, at, e, MASK_SOLID).fraction < 1)
			continue;
		if (random() < p)
			dodge_start(self, me, e);
		else
			dodge[me].from = dodge[me].until = level.framenum + 1;      // this one stood: no new roll for half a second
		return;
	}
}

/*
 * A sniper's peek. Of the players' 19554 sniper shots in 64 gangsta
 * demos 22% were a step out and back: 127 units sideways at the median,
 * the shot 0.9 s after leaving cover, half way back 0.4 s after it - and
 * 42% were fired passing through, 0.6% standing where they stood. After a
 * shot of its own at a man 300 or more off a bot with the rifle, with the
 * chance "bot_sniperpeek" (0.5), takes cover from him for the bolt's
 * time (the dodge: the nearest node out of his sight, or sideways off
 * his line) and then comes back out to where it fired from, its view on
 * where he was, for up to 2.5 s - seen again, that is the next shot
 * (the flick, botlib_ai.c) and the next step back; not seen within a
 * moment of being there, it goes its way. Otherwise it plays on: the
 * shot passing through.
 */
static struct {
	int     ws;             // its weapon's state last think
	qboolean out;           // coming back out
	int     from, until, there_at;
	vec3_t  spot, at;       // where it fired from, where he was
	int     him;
} peek[MAX_CLIENTS + 1];

static qboolean peek_on(edict_t *self)
{
	int me = self - g_edicts;
	return me >= 1 && me <= MAX_CLIENTS && peek[me].out && level.framenum >= peek[me].from && level.framenum < peek[me].until &&
		peek[me].until - level.framenum < 6 * HZ;
}

static void peek_tick(edict_t *self, int me)
{
	int ws = self->client->weaponstate, was = peek[me].ws;
	peek[me].ws = ws;
	if (!self->client->weapon || self->client->weapon->typeNum != SNIPER_NUM) {
		peek[me].out = false;
		return;
	}
	edict_t *e = self->enemy;
	if (ws == WEAPON_FIRING && was != WEAPON_FIRING && e && e->inuse && e->client && IS_ALIVE(e) && !OnSameTeam(self, e)) {
		float p = gi.cvar("bot_sniperpeek", "0.5", 0)->value;
		peek[me].out = false;
		if (p <= 0 || random() >= p || Distance(self->s.origin, e->s.origin) < 300 || !self->groundentity)
			return;
		dodge_start(self, me, e);
		dodge[me].from = level.framenum + 1;
		dodge[me].until = dodge[me].from + (int)((0.7f + 0.4f * random()) * HZ);
		VectorCopy(self->s.origin, peek[me].spot);
		VectorCopy(e->s.origin, peek[me].at);
		peek[me].him = e - g_edicts;
		peek[me].from = dodge[me].until;
		peek[me].until = peek[me].from + 5 * HZ / 2;
		peek[me].there_at = 0;
		peek[me].out = true;
		if (getenv("DN_SEE"))   // PEEK temporary
			gi.dprintf("PEEK %d c%d c%d cover %d dist %.0f\n", (int)level.framenum, me, peek[me].him, dodge[me].has_cover, Distance(self->s.origin, e->s.origin));
		return;
	}
	if (peek[me].out && level.framenum >= peek[me].from) {
		edict_t *h = g_edicts + peek[me].him;
		if (level.framenum >= peek[me].until || !h->inuse || !h->client || !IS_ALIVE(h)) {
			if (getenv("DN_SEE"))   // PEEK temporary
				gi.dprintf("PEEKEND %d c%d %s there %d\n", (int)level.framenum, me, level.framenum >= peek[me].until ? "time" : "dead", peek[me].there_at != 0);
			peek[me].out = false;
		}
	}
}

/*
 * A sniper rifle far off is no fight for anything but another: past
 * "bot_snipershy_range" (800) a bot without one does not take the man
 * with it on ("bot_snipershy", 1) - it gets out of his sight and goes
 * round to him over the players' pieces, keeping out of his view where
 * it can, to fight him close. Sniped at 1100-1560 units the bots crouched
 * and shot back, or stood (9 of 9 kills past 700, 12 Dec 2026). The
 * exceptions: a teammate in his sight within 500 of him - then, with the
 * chance "bot_snipershy_help" (0.35), it shoots - and a leg shot bot,
 * which can not get away. A fight begun closer is kept to 150 further.
 */
#define SHY_KEEP    (8 * HZ)    // it goes for him this long after it last saw him
static struct {
	int     at, him;            // when it last shunned him
	int     ran_at;             // the last run out of his sight
	int     plan_at;            // no new plan before
	int     help_at, help_him;  // the roll for helping a teammate
	qboolean help;
} shy[MAX_CLIENTS + 1];

qboolean BOTLIB_SniperFar(edict_t *self, edict_t *e)
{
	static cvar_t *on, *range, *helps;
	int me = self - g_edicts;
	if (!on) {
		on = gi.cvar("bot_snipershy", "1", 0);
		range = gi.cvar("bot_snipershy_range", "800", 0);
		helps = gi.cvar("bot_snipershy_help", "0.35", 0);
	}
	if (on->value <= 0 || me < 1 || me > MAX_CLIENTS || !teamplay->value || !team_round_going || !e || !e->inuse || !e->client ||
		!e->client->weapon || e->client->weapon->typeNum != SNIPER_NUM || !self->client || !self->client->weapon ||
		self->client->weapon->typeNum == SNIPER_NUM || self->client->leg_damage)
		return false;
	if (Distance(self->s.origin, e->s.origin) < range->value + (self->enemy == e ? 150 : 0))
		return false;
	int him = e - g_edicts;
	for (int c = 1; c <= game.maxclients && c <= MAX_CLIENTS; c++) {
		edict_t *t = g_edicts + c;
		if (c == me || !t->inuse || !t->client || !IS_ALIVE(t) || t->solid == SOLID_NOT || !OnSameTeam(self, t) ||
			Distance(t->s.origin, e->s.origin) > 500 || !visible(t, e, MASK_SOLID))
			continue;
		if (shy[me].help_him != him || level.framenum - shy[me].help_at > 4 * HZ || level.framenum < shy[me].help_at) {
			shy[me].help_him = him;
			shy[me].help = random() < helps->value;
		}
		shy[me].help_at = level.framenum;
		if (shy[me].help && getenv("DN_SEE"))   // SHY temporary
			gi.dprintf("SHYHELP %d c%d c%d\n", (int)level.framenum, me, him);
		return !shy[me].help;
	}
	return true;
}

// goes for a sniper it shunned: his number, 0 none
static int shy_of(edict_t *self)
{
	int me = self - g_edicts;
	if (me < 1 || me > MAX_CLIENTS || !shy[me].at || level.framenum < shy[me].at || level.framenum - shy[me].at > SHY_KEEP)
		return 0;
	edict_t *e = g_edicts + shy[me].him;
	if (!e->inuse || !e->client || !IS_ALIVE(e) || e->solid == SOLID_NOT || !self->client->weapon || self->client->weapon->typeNum == SNIPER_NUM)
		return 0;
	return shy[me].him;
}

// a frame in his sight: out of it, unless it is on its way round already
void BOTLIB_SniperShun(edict_t *self, edict_t *e)
{
	int me = self - g_edicts;
	if (me < 1 || me > MAX_CLIENTS)
		return;
	if (getenv("DN_SEE") && (shy[me].him != e - g_edicts || level.framenum - shy[me].at > HZ))   // SHY temporary
		gi.dprintf("SHY %d c%d c%d dist %.0f\n", (int)level.framenum, me, (int)(e - g_edicts), Distance(self->s.origin, e->s.origin));
	shy[me].at = level.framenum;
	shy[me].him = e - g_edicts;
	if (op_bot[me].plan_n && op_bot[me].run >= 0)
		return;
	// run for cover - then a moment for the way round to be found, not
	// back and forth in the open
	if (level.framenum < dodge[me].until || (shy[me].ran_at && level.framenum - shy[me].ran_at < 5 * HZ / 2 && level.framenum >= shy[me].ran_at))
		return;
	shy[me].ran_at = level.framenum;
	dodge_start(self, me, e);
}

qboolean BOTLIB_CoverActive(edict_t *self)
{
	int me = self - g_edicts;
	return me >= 1 && me <= MAX_CLIENTS && (dodge_on(self) || (level.framenum < burst[me].cover_until && level.framenum >= burst[me].cover_until - 4 * HZ));
}

void BOTLIB_BurstTick(edict_t *self, bot_input_t *bi, usercmd_t *ucmd)
{
	int me = self - g_edicts;
	float range = gi.cvar("bot_burst_range", "800", 0)->value;
	int tn = self->client && self->client->weapon ? self->client->weapon->typeNum : 0;
	if (me < 1 || me > MAX_CLIENTS)
		return;
	if (self->bot.see_enemies && self->enemy) {
		// how long he has been in sight, and how far
		if (burst[me].sight_last != level.framenum - 1 && burst[me].sight_last != level.framenum) {
			burst[me].sight_from = level.framenum;
			// a new sight far off: the first burst a few shots - or, now
			// and then (bot_glimpse_long, 0.25), the whole 10
			if (Distance(self->s.origin, self->enemy->s.origin) >= gi.cvar("bot_glimpse_range", "1000", 0)->value) {
				burst[me].shots = 0;
				burst[me].len = random() < gi.cvar("bot_glimpse_long", "0.25", 0)->value ? 10 : 2 + rand() % 3;
			}
		}
		burst[me].sight_last = level.framenum;
		burst[me].sight_d = Distance(self->s.origin, self->enemy->s.origin);
		burst[me].closein_until = 0;
	}
	float gr = gi.cvar("bot_glimpse_range", "1000", 0)->value;
	qboolean glimpse = self->bot.see_enemies && self->enemy && gr > 0 && burst[me].sight_d >= gr && level.framenum - burst[me].sight_from < HZ;
	qboolean pistol = tn == MK23_NUM || tn == DUAL_NUM;
	if (range <= 0 || (tn != M4_NUM && tn != MP5_NUM && !(pistol && glimpse)) || !self->enemy || !self->bot.see_enemies) {
		burst[me].shots = 0;
		return;
	}
	float d = Distance(self->s.origin, self->enemy->s.origin);
	if (d < 500) {
		burst[me].shots = 0;
		burst[me].hold_until = burst[me].cover_until = 0;
		return;
	}
	if (level.framenum < burst[me].hold_until && level.framenum >= burst[me].hold_until - 4 * HZ) {
		ucmd->buttons &= ~BUTTON_ATTACK;
		bi->actionflags &= ~ACTION_ATTACK;
		return;
	}
	if (d < range || !(ucmd->buttons & BUTTON_ATTACK))
		return;
	// a burst cut short (the aim off him a moment, him behind something):
	// a burst all the same, and the pause after it - the bots' bursts at
	// range ran 3 shots with 0.6 s between, the players' 6-7 with 2.3 s
	if (burst[me].shots >= 2 && level.framenum - burst[me].last_shot > 2) {
		burst[me].next_ok = burst[me].last_shot + (int)((d < 1000 ? 1 + random() : 1.5f + 1.5f * random()) * gi.cvar("bot_burst_pause", "1", 0)->value * HZ);
		burst[me].shots = 0;
	}
	if (level.framenum < burst[me].next_ok && level.framenum >= burst[me].next_ok - 4 * HZ) {
		ucmd->buttons &= ~BUTTON_ATTACK;
		bi->actionflags &= ~ACTION_ATTACK;
		return;
	}
	burst[me].last_shot = level.framenum;
	if (!burst[me].len)
		burst[me].len = 4 + rand() % 7;

	if (pistol && self->client->weaponstate != WEAPON_READY)
		return;                             // (a pistol's shots, not its frames)
	if (++burst[me].shots < burst[me].len)
		return;
	// the burst is out: hold, and off the line
	burst[me].shots = 0;
	burst[me].len = 4 + rand() % 7;
	float pause = (d < 1000 ? 1 + random() : 1.5f + 1.5f * random()) * gi.cvar("bot_burst_pause", "1", 0)->value;
	burst[me].hold_until = level.framenum + (int)(pause * HZ);
	burst[me].cover_until = level.framenum + (int)(min(pause, 1.5f) * HZ);
	burst[me].has_cover = cover_find(self, self->enemy->s.origin, burst[me].cover);
	burst[me].side = (rand() & 1) ? 1 : -1;
	if (getenv("DN_SEE"))   // BURST temporary
		gi.dprintf("BURST %d c%d d %.0f pause %.1f cover %d\n", (int)level.framenum, me, d, pause, burst[me].has_cover);
}

// the move to cover: as the close-gun rush moves, the aim botlib's
static qboolean fg_cover_run(edict_t *self, int me, float yaw, usercmd_t *ucmd)
{
	vec3_t to;
	if (dodge_on(self)) {
		qboolean cover = dodge[me].has_cover;
		if (cover) {
			VectorSubtract(dodge[me].cover, self->s.origin, to);
			to[2] = 0;
			if (VectorNormalize(to) < 24)
				return false;       // there
			cover = fg_rush_floor(self, to);
		}
		if (!cover) {
			VectorCopy(dodge[me].dir, to);
			vec3_t end;
			VectorMA(self->s.origin, 24, to, end);
			if (gi.trace(self->s.origin, self->mins, self->maxs, end, self, MASK_PLAYERSOLID).fraction < 1 || !fg_rush_floor(self, to)) {
				// a wall or a drop that side: the other
				VectorNegate(to, to);
				VectorCopy(to, dodge[me].dir);
			}
		}
	} else if (burst[me].has_cover) {
		VectorSubtract(burst[me].cover, self->s.origin, to);
		to[2] = 0;
		if (VectorNormalize(to) < 24)
			return false;   // there
	} else if (self->enemy) {
		vec3_t e = { self->enemy->s.origin[0] - self->s.origin[0], self->enemy->s.origin[1] - self->s.origin[1], 0 };
		VectorNormalize(e);
		VectorSet(to, -e[1] * burst[me].side, e[0] * burst[me].side, 0);
	} else
		return false;
	if (!fg_rush_floor(self, to))
		return false;
	vec3_t vd, v = { self->velocity[0], self->velocity[1], 0 }, wish;
	VectorScale(to, 400, vd);
	float keys = BOTLIB_BestPush(v, vd, self->groundentity != NULL, wish);
	vec3_t angles = { 0, yaw, 0 }, forward, right;
	AngleVectors(angles, forward, right, NULL);
	ucmd->upmove = 0;
	ucmd->forwardmove = keys * DotProduct(wish, forward);
	ucmd->sidemove = keys * DotProduct(wish, right);
	return true;
}

// the same with nobody in sight: the view is whatever it was turned to
qboolean BOTLIB_DodgeRun(edict_t *self, bot_input_t *bi, usercmd_t *ucmd)
{
	int me = self - g_edicts;
	if (!dodge_on(self) || self->bot.see_enemies || self->waterlevel > 1 || self->client->leg_damage || self->solid == SOLID_NOT)
		return false;
	return fg_cover_run(self, me, bi->viewangles[YAW], ucmd);
}

// a sniper back out to where it fired from, its view on where he was
qboolean BOTLIB_PeekRun(edict_t *self, bot_input_t *bi, usercmd_t *ucmd)
{
	int me = self - g_edicts;
	if (!peek_on(self) || self->bot.see_enemies || self->waterlevel > 1 || self->client->leg_damage || self->solid == SOLID_NOT)
		return false;
	vec3_t eye = { self->s.origin[0], self->s.origin[1], self->s.origin[2] + self->viewheight }, d, ang, to;
	VectorSubtract(peek[me].at, eye, d);
	d[2] += 8;
	vectoangles(d, ang);
	if (ang[PITCH] > 180)
		ang[PITCH] -= 360;
	bi->viewangles[YAW] = ang[YAW];
	bi->viewangles[PITCH] = ang[PITCH];
	ucmd->angles[YAW] = ANGLE2SHORT(ang[YAW]);
	ucmd->angles[PITCH] = ANGLE2SHORT(ang[PITCH]);
	ucmd->upmove = 0;
	VectorSubtract(peek[me].spot, self->s.origin, to);
	to[2] = 0;
	if (VectorNormalize(to) < 20) {
		// there, and he is not: a moment's look, then its way
		if (!peek[me].there_at)
			peek[me].there_at = level.framenum;
		if (level.framenum - peek[me].there_at > 6 + rand() % 5) {
			if (getenv("DN_SEE"))   // PEEK temporary
				gi.dprintf("PEEKEND %d c%d gone\n", (int)level.framenum, me);
			peek[me].out = false;
		}
		ucmd->forwardmove = ucmd->sidemove = 0;
		return true;
	}
	if (!fg_rush_floor(self, to)) {
		peek[me].out = false;
		return false;
	}
	vec3_t vd, v = { self->velocity[0], self->velocity[1], 0 }, wish;
	VectorScale(to, 300, vd);
	float keys = BOTLIB_BestPush(v, vd, self->groundentity != NULL, wish);
	vec3_t angles = { 0, ang[YAW], 0 }, forward, right;
	AngleVectors(angles, forward, right, NULL);
	ucmd->forwardmove = keys * DotProduct(wish, forward);
	ucmd->sidemove = keys * DotProduct(wish, right);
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
	if (BOTLIB_CoverActive(self) && fg_cover_run(self, me, yaw, ucmd)) {
		fg_bot[me].piece = -1;
		fg_bot[me].crouched = false;
		return true;
	}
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
#define LF_BINS         16
#define LF_BIN_DEG      (360.0f / LF_BINS)

typedef struct {
	long long key;          // -1 free
	float   v[3];
	int     n;
	int     crouched;       // of the n, frames he was crouched
	unsigned short bin[LF_BINS];    // the views by yaw, LF_BIN_DEG wide
	signed char pit[LF_BINS];       // and their mean pitch
} lf_cell_t;

static lf_cell_t *lf;

// side: 0 every round, 1 + op.side's index those with the enemy there
static long long lf_key(const vec3_t o, int oct, int side)
{
	return ((long long)fl_key(o[0], o[1], o[2]) * 16 + oct) * (OP_SIDES + 1) + side;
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
	memset(lf, 0, sizeof(*lf) * LF_HASH);
	for (int i = 0; i < LF_HASH; i++)
		lf[i].key = -1;
	float *psum = calloc((size_t)LF_HASH * LF_BINS, sizeof(float));
	int frames = 0;
	for (int r = 0; r < op.count; r++) {
		const op_run_t *run = &op.runs[r];
		for (int k = 0; k + 1 < run->n; k++) {
			const op_frame_t *a = &run->f[k], *b = &run->f[k + 1];
			vec3_t o, ang, fwd;
			op_origin(a, o);
			int oct = lf_oct((b->o[0] - a->o[0]) * 10.0f, (b->o[1] - a->o[1]) * 10.0f);
			VectorSet(ang, a->pitch * 0.1f, a->yaw * 0.1f, 0);
			AngleVectors(ang, fwd, NULL, NULL);
			// into every round's view, and its side's
			int sides[2] = { 0, 1 + run->side };
			for (int si = 0; si < (run->side >= 0 ? 2 : 1); si++) {
				int side = sides[si];
				lf_cell_t *c = lf_find(lf_key(o, oct, side), true);
				if (!c)
					continue;
				if (!c->n) {
					VectorClear(c->v);
					c->crouched = 0;
				}
				c->crouched += (a->flags & OPF_CROUCH) != 0;
				VectorAdd(c->v, fwd, c->v);
				c->n++;
				int b = (int)floorf(anglemod(ang[YAW]) / LF_BIN_DEG + 0.5f) & (LF_BINS - 1);
				if (c->bin[b] < 65535) {
					c->bin[b]++;
					if (psum)
						psum[(size_t)(c - lf) * LF_BINS + b] += ang[PITCH] > 180 ? ang[PITCH] - 360 : ang[PITCH];
				}
				if (!side)
					frames++;
			}
		}
	}
	int used = 0, busy = 0, split = 0;
	for (int i = 0; i < LF_HASH; i++) {
		if (lf[i].key == -1)
			continue;
		used++;
		for (int b = 0; b < LF_BINS; b++)
			if (lf[i].bin[b] && psum)
				lf[i].pit[b] = (signed char)Q_clipf(psum[(size_t)i * LF_BINS + b] / lf[i].bin[b], -89, 89);
		// places the players' views do not agree in: their mean points
		// at none of them
		if (lf[i].n >= 20) {
			busy++;
			split += VectorLength(lf[i].v) < 0.7f * lf[i].n;
		}
	}
	free(psum);
	gi.dprintf("bot look field: %d frames of the players' views, %d places, %d enemy spawns told apart; of %d places with 20 views or more, %d looked more ways than one\n", frames, used, op.nsides, busy, split);
}

// the players' view here, moving this way, in the rounds the enemy came
// from this side (-1: all of them): false if they never were
static qboolean lf_view_side(const vec3_t o, int oct, int side, vec3_t ang)
{
	vec3_t sum = { 0, 0, 0 };
	int n = 0;
	for (int dx = -1; dx <= 1; dx++)
		for (int dy = -1; dy <= 1; dy++) {
			vec3_t p = { o[0] + dx * FL_CELL, o[1] + dy * FL_CELL, o[2] };
			lf_cell_t *c = lf_find(lf_key(p, oct, side + 1), false);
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

static qboolean lf_view(const vec3_t o, int oct, int side, vec3_t ang)
{
	return (side >= 0 && lf_view_side(o, oct, side, ang)) || lf_view_side(o, oct, -1, ang);
}

static struct {
	int     at;             // the frame the view was last set, +1
	float   yaw, pitch;
	float   mode_yaw;       // the way of the players' it has taken to look
	int     mode_until;     // and till when
	int     mode_seen;      // the frame it last looked that way
	int     crouch_until;   // crouched (or not) till this frame, as decided
	qboolean crouch;
	qboolean turning;       // on its way to the players' view; else held
} lf_bot[MAX_CLIENTS + 1];

/*
 * The players' views here as they were, not their mean: from a spot with
 * a door to the left and a window to the right the mean is the wall
 * between (bot_lookmodes 1). The views of the place and its neighbours
 * by yaw, the peaks among them (a sixth of the views or more within a
 * bin either side); the bot takes one - by its share, and sooner one
 * toward a `bias` yaw (the enemy's way in, a man known of: weights bw) -
 * and keeps to it for 2-5 s (1.5-3 on the move) while the place it has
 * come to still has a peak that way, as a player holds a view and then
 * checks the other. *toward: the peak taken is within 45 degrees of
 * that bias.
 */
static qboolean lf_gather(const vec3_t o, int oct, int side, float *h, float *ps)
{
	float total = 0;
	memset(h, 0, sizeof(float) * LF_BINS);
	memset(ps, 0, sizeof(float) * LF_BINS);
	for (int dx = -1; dx <= 1; dx++)
		for (int dy = -1; dy <= 1; dy++) {
			vec3_t p = { o[0] + dx * FL_CELL, o[1] + dy * FL_CELL, o[2] };
			lf_cell_t *c = lf_find(lf_key(p, oct, side + 1), false);
			if (!c || !c->n)
				continue;
			float w = (dx || dy) ? 1 : 3;
			for (int b = 0; b < LF_BINS; b++) {
				h[b] += w * c->bin[b];
				ps[b] += w * c->bin[b] * c->pit[b];
				total += w * c->bin[b];
			}
		}
	return total >= 9;      // (three views in the place itself)
}

static qboolean lf_pick(int me, const vec3_t o, int oct, int side, const float *bias, const float *bw, int nbias, vec3_t ang, qboolean *toward)
{
	float h[LF_BINS], ps[LF_BINS];
	if (!(side >= 0 && lf_gather(o, oct, side, h, ps)) && !lf_gather(o, oct, -1, h, ps))
		return false;
	float total = 0;
	for (int b = 0; b < LF_BINS; b++)
		total += h[b];
	struct { float yaw, pitch, w; } pk[LF_BINS];
	int np = 0, top = 0;
	for (int b = 0; b < LF_BINS; b++) {
		int l = (b + LF_BINS - 1) % LF_BINS, r = (b + 1) % LF_BINS;
		if (h[b] > h[top])
			top = b;
		float m = h[l] + h[b] + h[r];
		if (h[b] <= 0 || h[b] < h[l] || h[b] <= h[r] || m < total / 6)
			continue;
		pk[np].yaw = anglemod((b + (h[r] - h[l]) / m) * LF_BIN_DEG);
		pk[np].pitch = (ps[l] + ps[b] + ps[r]) / m;
		pk[np++].w = m;
	}
	if (!np) {      // spread all round: the most looked way
		pk[0].yaw = top * LF_BIN_DEG;
		pk[0].pitch = h[top] > 0 ? ps[top] / h[top] : 0;
		pk[np++].w = 1;
	}
	int pick = -1;
	if (lf_bot[me].mode_until > level.framenum && lf_bot[me].mode_seen >= level.framenum - HZ && lf_bot[me].mode_seen <= level.framenum)
		for (int k = 0; k < np; k++)
			if (fabsf(anglemod(pk[k].yaw - lf_bot[me].mode_yaw + 180) - 180) < 35 &&
				(pick < 0 || pk[k].w > pk[pick].w))
				pick = k;
	if (pick < 0) {
		float w[LF_BINS], sum = 0;
		for (int k = 0; k < np; k++) {
			// on the move mostly the way most of them looked
			w[k] = oct == LF_STILL ? pk[k].w : pk[k].w * pk[k].w / total;
			for (int j = 0; j < nbias; j++)
				if (fabsf(anglemod(pk[k].yaw - bias[j] + 180) - 180) < 45)
					w[k] *= 1 + 6 * bw[j];
			sum += w[k];
		}
		float roll = random() * sum;
		for (pick = 0; pick < np - 1 && roll >= w[pick]; pick++)
			roll -= w[pick];
		lf_bot[me].mode_until = level.framenum + (int)((oct == LF_STILL ? 2 + 3 * random() : 1.5f + 1.5f * random()) * HZ);
		if (getenv("DN_OP"))    // LOOKMODE temporary
			gi.dprintf("LOOKMODE %d c%d peaks %d took %.0f (%.0f%%) still %d\n", (int)level.framenum, me, np, pk[pick].yaw, 100 * pk[pick].w / total, oct == LF_STILL);
	}
	lf_bot[me].mode_yaw = pk[pick].yaw;
	lf_bot[me].mode_seen = level.framenum;
	VectorSet(ang, pk[pick].pitch, pk[pick].yaw, 0);
	for (int j = 0; j < nbias; j++)
		toward[j] = fabsf(anglemod(pk[pick].yaw - bias[j] + 180) - 180) < 45;
	return true;
}

static int op_side_now(edict_t *self);
// where the players looked from here moving as it moves, for a view that
// is not the look field's own (a jump's run-up and flight): false with
// none known, or a wall within 100 units that way
qboolean BOTLIB_FieldLook(edict_t *self, float *yaw, float *pitch)
{
	int me = self - g_edicts;
	vec3_t ang, fwd, end, eye = { self->s.origin[0], self->s.origin[1], self->s.origin[2] + self->viewheight };
	qboolean toward[2];
	if (me < 1 || me > MAX_CLIENTS || !lf || gi.cvar("bot_lookmodes", "1", 0)->value <= 0 ||
		!lf_pick(me, self->s.origin, lf_oct(self->velocity[0], self->velocity[1]), op_side_now(self), NULL, NULL, 0, ang, toward))
		return false;
	AngleVectors(ang, fwd, NULL, NULL);
	VectorMA(eye, 100, fwd, end);
	if (gi.trace(eye, NULL, NULL, end, self, MASK_SOLID).fraction < 1)
		return false;
	*yaw = ang[YAW];
	*pitch = ang[PITCH];
	return true;
}

// how often the players were crouched here, moving this way
static float lf_crouch_rate(const vec3_t o, int oct)
{
	int n = 0, c = 0;
	for (int dx = -1; dx <= 1; dx++)
		for (int dy = -1; dy <= 1; dy++) {
			vec3_t p = { o[0] + dx * FL_CELL, o[1] + dy * FL_CELL, o[2] };
			lf_cell_t *cell = lf_find(lf_key(p, oct, 0), false);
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
// can it hear him: his running steps (no slippers) within bot_hear_steps,
// his shots (no silencer) within bot_hear_shots, where the sound carries
static qboolean bot_audible(edict_t *self, edict_t *e, float d)
{
	static cvar_t *steps, *shots;
	if (!steps) {
		steps = gi.cvar("bot_hear_steps", "1000", 0);
		shots = gi.cvar("bot_hear_shots", "2000", 0);
	}
	qboolean noisy = false;
	float sp = sqrtf(e->velocity[0] * e->velocity[0] + e->velocity[1] * e->velocity[1]);
	if (d < steps->value && e->groundentity && sp > 150 && !INV_AMMO(e, SLIP_NUM))
		noisy = true;
	if (d < shots->value && (e->client->weaponstate == WEAPON_FIRING || e->client->weaponstate == WEAPON_BURSTING) && !INV_AMMO(e, SIL_NUM))
		noisy = true;
	return noisy && gi.inPHS(self->s.origin, e->s.origin);
}

static int op_heard_at[MAX_CLIENTS + 1];     // the frame it last turned to steps it heard, +1

// turning to something it heard this frame: the turn limit gives it the flick
qboolean BOTLIB_HeardNow(edict_t *self)
{
	int me = self - g_edicts;
	return me >= 1 && me <= MAX_CLIENTS && op_heard_at[me] == level.framenum + 1;
}

static qboolean op_heard(edict_t *self, vec3_t ang)
{
	if (self->bot.see_enemies || !self->client || !BOTLIB_FireAB(self) || BOTLIB_SkillLevel(self) <= gi.cvar("bot_hearskill", "5", 0)->value)
		return false;
	// everyone it hears, the ones shooting first, then the nearest: the
	// first with a place in sight he comes to (the nearest alone, steps
	// under a roof, left a bot on it back to the man shooting at it)
	edict_t *cand[MAX_CLIENTS];
	float key[MAX_CLIENTS];
	int nc = 0;
	for (int i = 1; i <= game.maxclients && nc < MAX_CLIENTS; i++) {
		edict_t *e = g_edicts + i;
		if (e == self || !e->inuse || !e->client || e->health <= 0 || e->solid != SOLID_BBOX || OnSameTeam(self, e))
			continue;
		float d = Distance(self->s.origin, e->s.origin);
		if (!bot_audible(self, e, d))
			continue;
		qboolean shooting = e->client->weaponstate == WEAPON_FIRING || e->client->weaponstate == WEAPON_BURSTING;
		int j = nc++;
		float kk = d - (shooting ? 100000 : 0);
		while (j > 0 && key[j - 1] > kk) {
			cand[j] = cand[j - 1];
			key[j] = key[j - 1];
			j--;
		}
		cand[j] = self == e ? NULL : e;
		key[j] = kk;
	}
	// not at him through the wall - at where he will come into view: on
	// along his way ("bot_hear_lead", 1.5 s), the first point its eyes reach
	// (aimed at him behind the wall the bots looked away from the corners
	// the players' views had them on, and fired later: 4.6 s after ACTION)
	vec3_t eyes = { self->s.origin[0], self->s.origin[1], self->s.origin[2] + self->viewheight }, p, dir;
	float lead = gi.cvar("bot_hear_lead", "1.5", 0)->value;
	qboolean found = false;
	edict_t *best = NULL;
	float best_d = 0;
	for (int c = 0; c < nc && c < 4 && !found; c++) {
		edict_t *e = cand[c];
		for (float t = 0; t <= lead && !found; t += 0.1f) {
			VectorMA(e->s.origin, t, e->velocity, p);
			p[2] = e->s.origin[2] + e->viewheight;
			trace_t tr = gi.trace(eyes, NULL, NULL, p, self, MASK_SOLID);
			if (tr.fraction >= 1) {
				// and his way there is open (not through the wall he runs at)
				trace_t tw = gi.trace(e->s.origin, e->mins, e->maxs, (vec3_t){ p[0], p[1], e->s.origin[2] }, e, MASK_PLAYERSOLID);
				found = tw.fraction >= 1;
				break;
			}
		}
		if (found) {
			best = e;
			best_d = Distance(self->s.origin, e->s.origin);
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
	if (self - g_edicts >= 1 && self - g_edicts <= MAX_CLIENTS)
		op_heard_at[self - g_edicts] = level.framenum + 1;
	return true;
}

/*
 * Where the enemy comes from: at LIGHTS each team's spawn spots are taken
 * (the living players' positions), and the shortest ways out of them over
 * the nav graph are worked out (a Dijkstra from all of them at once, again
 * whenever one of that team dies: the spawns of the living). A bot with no
 * one in sight looks along the enemy's way to it - at the farthest point of
 * that way it can see, the corner he would come round ("bot_spawnlook",
 * the weight given it against the players' recorded views, fading to a
 * quarter over "bot_spawnlook_fade" (45) seconds of the round, as the
 * enemy spreads out). Players know which side the other team starts on;
 * the bots' look field, summed over rounds with the enemy on either side,
 * cancelled out in the middle of the map.
 */
#define TV_MAXCHAIN 40
static struct {
	int     n;              // numnodes it was built for
	float   *dist;
	short   *parent;        // next node on the way back to a spawn
	unsigned alive;         // the team's living players it was built from
	int     built_at;
} tv_team[3];
static int tv_lca_frame = -1;
static vec3_t tv_spawn[MAX_CLIENTS + 1];
static qboolean tv_has_spawn[MAX_CLIENTS + 1];
static struct {
	int     at, node;
	vec3_t  target;
	qboolean ok;
} tv_bot[MAX_CLIENTS + 1];

// the side the enemy came in from this round, as op.side has them: -1
// unknown, or a spawn no piece was recorded with
static int op_side_now(edict_t *self)
{
	if (!self->client || !self->client->resp.team || !op.nsides)
		return -1;
	for (int c = 1; c <= game.maxclients && c <= MAX_CLIENTS; c++) {
		edict_t *e = g_edicts + c;
		if (!tv_has_spawn[c] || !e->inuse || !e->client || !e->client->resp.team || e->client->resp.team == self->client->resp.team)
			continue;
		for (int i = 0; i < op.nsides; i++)
			if (Distance(tv_spawn[c], op.side[i]) < OP_SIDE_NEAR)
				return i;
	}
	return -1;
}

/*
 * What a bot knows of where the enemy is: what it saw, heard, or was shot
 * from, and what its teammates saw and heard (called out: a second late),
 * each enemy's last known place. A place it goes to and finds empty is
 * cleared for the whole team. It is forgotten at the next LIGHTS, and
 * after bot_know_forget seconds. The hunt goes by this, never by where
 * the enemy really is; with nothing known, toward the spawns of the ones
 * still alive.
 *   bot_know_forget   seconds a place is believed (30)
 *   bot_know_look     seconds a bot keeps looking toward one heard or
 *                     lost from sight (4)
 */
#define KM_MAX          64
#define KM_CALLOUT      (1 * HZ)
#define KM_CLEAR_NEAR   350     // this near a place, in sight of it, and he is not there
enum { KM_SEEN = 1, KM_HEARD, KM_HURT };
static struct {
	vec3_t  o;
	int     at;             // level.framenum it was learnt, 0 never
	byte    how;
} km[KM_MAX + 1][KM_MAX + 1];  // [bot][enemy]
static int km_round_at;
static int km_clear[3][KM_MAX + 1];   // per team: places of him learnt up to here are gone

static void km_note(edict_t *self, edict_t *e, int how, float err)
{
	int me = self - g_edicts, him = e - g_edicts;
	if (me < 1 || me > KM_MAX || him < 1 || him > KM_MAX)
		return;
	VectorCopy(e->s.origin, km[me][him].o);
	if (err > 0) {      // heard, not seen: about there
		float a = random() * 2 * M_PI, r = err * sqrtf(random());
		km[me][him].o[0] += cosf(a) * r;
		km[me][him].o[1] += sinf(a) * r;
	}
	km[me][him].at = level.framenum;
	km[me][him].how = how;
}

static int watch_at[MAX_CLIENTS + 1][KM_MAX + 1];       // when it saw him, or was hit by him, itself
static void watch_note(edict_t *self, edict_t *e)
{
	int me = self - g_edicts, him = e - g_edicts;
	if (me >= 1 && me <= MAX_CLIENTS && him >= 1 && him <= KM_MAX)
		watch_at[me][him] = level.framenum;
}

void BOTLIB_KnowSeen(edict_t *self, edict_t *e)
{
	watch_note(self, e);
	km_note(self, e, KM_SEEN, 0);
}

void BOTLIB_KnowHurt(edict_t *self, edict_t *attacker)
{
	if (attacker && attacker->client && attacker != self && !OnSameTeam(self, attacker))
		watch_note(self, attacker),
		km_note(self, attacker, KM_HURT, 0.15f * Distance(self->s.origin, attacker->s.origin));
}

// the freshest place of him the bot knows, its own or called out; false none
static qboolean km_where(edict_t *self, int him, vec3_t o, int *age, int *how)
{
	static cvar_t *forget;
	if (!forget)
		forget = gi.cvar("bot_know_forget", "30", 0);
	int team = self->client ? self->client->resp.team : 0;
	if (him < 1 || him > KM_MAX || team < 1 || team > 2)
		return false;
	int best_at = 0, me = self - g_edicts;
	for (int c = 1; c <= game.maxclients && c <= KM_MAX; c++) {
		edict_t *t = g_edicts + c;
		if (!t->inuse || !t->client || t->client->resp.team != team)
			continue;
		int at = km[c][him].at;
		if (!at || at <= km_round_at || at <= km_clear[team][him])
			continue;
		if (c != me && (!t->is_bot || level.framenum - at < KM_CALLOUT))
			continue;   // a teammate's, once he has called it out
		if (at > best_at) {
			best_at = at;
			VectorCopy(km[c][him].o, o);
			if (how)
				*how = km[c][him].how;
		}
	}
	if (!best_at || level.framenum - best_at > forget->value * HZ)
		return false;
	if (age)
		*age = level.framenum - best_at;
	return true;
}

static qboolean km_enemy(edict_t *self, edict_t *e)
{
	return e != self && e->inuse && e->client && e->client->resp.team && e->solid != SOLID_NOT && e->health > 0 && !OnSameTeam(self, e);
}

/*
 * The man to keep the eyes on: of those it saw itself (or was hit by) in
 * the last bot_watch (3 s), fought or not, the one it watches already
 * unless another was seen a second later. The watch kept to the man it
 * had been fighting: from one it let be, flanked or would not fight (a
 * far sniper) it turned its back, him in sight (12 Dec 2026).
 */
qboolean BOTLIB_ManWatched(edict_t *self, vec3_t o)
{
	static int on[MAX_CLIENTS + 1];
	int me = self - g_edicts, team = self->client ? self->client->resp.team : 0;
	if (me < 1 || me > MAX_CLIENTS || me > KM_MAX || team < 1 || team > 2)
		return false;
	int secs = gi.cvar("bot_watch", "3", 0)->value * HZ, best = 0, bat = 0;
	for (int c = 1; c <= game.maxclients && c <= KM_MAX; c++) {
		int at = watch_at[me][c];       // (his place found empty since: he is about there still)
		if (!at || !km[me][c].at || at <= km_round_at || at > level.framenum || level.framenum - at > secs ||
			!km_enemy(self, g_edicts + c) || Distance(km[me][c].o, self->s.origin) < 48)
			continue;
		if (c == on[me])
			at += HZ;
		if (at > bat) {
			bat = at;
			best = c;
		}
	}
	on[me] = best;
	if (!best)
		return false;
	VectorCopy(km[me][best].o, o);
	return true;
}

/*
 * Bandaging it can not shoot: out of sight till it is done
 * ("bot_bandagehide", 1). With a man in sight, or known of in the last
 * 5 s and the line to his place open, to cover; else it stays where it is
 * hidden, no hunting and no new piece. (The bandage went on at a crouch
 * whatever it was doing, the way up to the enemy too.) The exception: a
 * teammate within 1000 of it fighting a man within 1500 - on to help.
 */
static qboolean bandage_hides(edict_t *self)
{
	gclient_t *cl = self->client;
	if (!cl || !teamplay->value || !team_round_going || lights_camera_action > 0 || !IS_ALIVE(self) || self->solid == SOLID_NOT ||
		gi.cvar("bot_bandagehide", "1", 0)->value <= 0 || !(cl->bandaging || cl->bandage_stopped || cl->weaponstate == WEAPON_BANDAGING))
		return false;
	for (int c = 1; c <= game.maxclients && c <= MAX_CLIENTS && c <= KM_MAX; c++) {
		edict_t *t = g_edicts + c;
		if (t == self || !t->inuse || !t->client || !IS_ALIVE(t) || t->solid == SOLID_NOT || !OnSameTeam(self, t) || Distance(t->s.origin, self->s.origin) > 1000)
			continue;
		for (int h = 1; h <= game.maxclients && h <= KM_MAX; h++) {
			edict_t *e = g_edicts + h;
			if (!km_enemy(self, e) || Distance(e->s.origin, self->s.origin) > 1500)
				continue;
			if ((t->is_bot && t->bot.see_enemies && t->enemy == e) || (!t->is_bot && visible(t, e, MASK_SOLID) && infront(t, e)))
				return false;
		}
	}
	return true;
}

// in sight, or in the open to the place of one known about lately: where he is
static qboolean bandage_open(edict_t *self, vec3_t at)
{
	if (self->bot.see_enemies && self->enemy) {
		VectorCopy(self->enemy->s.origin, at);
		return true;
	}
	for (int c = 1; c <= game.maxclients && c <= KM_MAX; c++) {
		int age;
		if (km_enemy(self, g_edicts + c) && km_where(self, c, at, &age, NULL) && age < 5 * HZ && Distance(at, self->s.origin) < 2500 && pl_sees(at, self->s.origin))
			return true;
	}
	return false;
}

// to cover from there, as a dodge goes
static void bandage_cover(edict_t *self, int me, const vec3_t at)
{
	if (dodge_on(self))
		return;
	vec3_t to = { at[0] - self->s.origin[0], at[1] - self->s.origin[1], 0 };
	VectorNormalize(to);
	dodge[me].by = 0;
	dodge[me].from = level.framenum;
	dodge[me].until = level.framenum + HZ;
	dodge[me].has_cover = cover_find(self, at, dodge[me].cover);
	int s = level.framenum / (2 * HZ) & 1;
	VectorSet(dodge[me].dir, s ? to[1] : -to[1], s ? -to[0] : to[0], 0);
	if (getenv("DN_SEE"))   // BANDAGE temporary
		gi.dprintf("BANDCOVER %d c%d see %d cover %d\n", (int)level.framenum, me, self->bot.see_enemies, dodge[me].has_cover);
}

// once a frame: is it hiding while it bandages, and to cover if it must
qboolean BOTLIB_BandageHold(edict_t *self)
{
	static int asked_at[MAX_CLIENTS + 1];
	static qboolean answer[MAX_CLIENTS + 1];
	int me = self - g_edicts;
	if (me < 1 || me > MAX_CLIENTS)
		return false;
	if (asked_at[me] != level.framenum + 1) {
		vec3_t at;
		asked_at[me] = level.framenum + 1;
		answer[me] = bandage_hides(self);
		if (answer[me] && bandage_open(self, at))
			bandage_cover(self, me, at);
	}
	return answer[me];
}

// about to bandage: not in the open - to cover first
qboolean BOTLIB_BandageExposed(edict_t *self)
{
	int me = self - g_edicts;
	vec3_t at;
	if (me < 1 || me > MAX_CLIENTS || gi.cvar("bot_bandagehide", "1", 0)->value <= 0 || !teamplay->value || !bandage_open(self, at))
		return false;
	bandage_cover(self, me, at);
	return true;
}

// once a think: what it hears, and the places it finds empty
void BOTLIB_KnowUpdate(edict_t *self)
{
	int me = self - g_edicts;
	if (!teamplay->value || !team_round_going || me < 1 || me > KM_MAX || !self->client || self->health <= 0)
		return;
	if (me <= MAX_CLIENTS)
		dodge_tick(self, me);
		peek_tick(self, me);
	vec3_t eyes = { self->s.origin[0], self->s.origin[1], self->s.origin[2] + self->viewheight };
	for (int c = 1; c <= game.maxclients && c <= KM_MAX; c++) {
		edict_t *e = g_edicts + c;
		if (!km_enemy(self, e))
			continue;
		float d = Distance(self->s.origin, e->s.origin);
		if (bot_audible(self, e, d) && !(km[me][c].at == level.framenum && km[me][c].how == KM_SEEN))
			km_note(self, e, KM_HEARD, 32 + 0.1f * d);
		vec3_t o;
		int age;
		if (km_where(self, c, o, &age, NULL) && age > 15 && Distance(o, self->s.origin) < KM_CLEAR_NEAR) {
			vec3_t p = { o[0], o[1], o[2] + 16 };
			trace_t tr = gi.trace(eyes, NULL, NULL, p, self, MASK_SOLID);
			if (tr.fraction >= 1) {     // looked, and he is not there
				km_clear[self->client->resp.team][c] = level.framenum;
				if (getenv("DN_POS"))   // KNOW temporary
					gi.dprintf("KNOWCLEAR %d c%d c%d age %d\n", (int)level.framenum, me, c, age);
			}
		}
	}
}

// where to hunt: each living enemy's known place; with none known, the
// spawns of the living (*guess). How many in out.
static int km_targets(edict_t *self, vec3_t *out, int max, qboolean *guess)
{
	int n = 0;
	*guess = false;
	for (int c = 1; c <= game.maxclients && c <= KM_MAX && n < max; c++) {
		edict_t *e = g_edicts + c;
		if (km_enemy(self, e) && km_where(self, c, out[n], NULL, NULL))
			n++;
	}
	if (n)
		return n;
	*guess = true;
	for (int c = 1; c <= game.maxclients && c <= MAX_CLIENTS && n < max; c++) {
		edict_t *e = g_edicts + c;
		if (km_enemy(self, e) && tv_has_spawn[c])
			VectorCopy(tv_spawn[c], out[n++]);
	}
	return n;
}

// the view toward the freshest place heard of or lost from sight lately
static qboolean km_look(edict_t *self, vec3_t ang, float *w)
{
	float secs = gi.cvar("bot_know_look", "4", 0)->value;
	int best_age = (int)(secs * HZ) + 1;
	vec3_t best;
	for (int c = 1; c <= game.maxclients && c <= KM_MAX; c++) {
		edict_t *e = g_edicts + c;
		vec3_t o;
		int age, how;
		if (km_enemy(self, e) && km_where(self, c, o, &age, &how) && age < best_age) {
			best_age = age;
			VectorCopy(o, best);
		}
	}
	if (best_age > secs * HZ)
		return false;
	vec3_t eyes = { self->s.origin[0], self->s.origin[1], self->s.origin[2] + self->viewheight }, dir;
	best[2] += 22;
	VectorSubtract(best, eyes, dir);
	if (VectorLength(dir) < 128)
		return false;
	vectoangles(dir, ang);
	if (ang[PITCH] > 180)
		ang[PITCH] -= 360;
	*w = 0.8f * (1 - best_age / (secs * HZ));
	return true;
}

// keep only the pieces recorded with the enemy on the side it is on now,
// if any are, with the chance p; dist alongside (may be NULL)
static int op_by_side(edict_t *self, int *list, float *dist, int n, float p)
{
	if (n < 2 || p <= 0 || (p < 1 && random() >= p))
		return n;
	const char *ab = getenv("DN_SIDE");    // A/B temporary: only this team chooses by side
	if (ab && self->client && self->client->resp.team != atoi(ab))
		return n;
	int side = op_side_now(self);
	if (side < 0)
		return n;
	int m = 0;
	for (int c = 0; c < n; c++)
		if (op.runs[list[c]].side == side)
			m++;
	if (!m)
		return n;
	m = 0;
	for (int c = 0; c < n; c++)
		if (op.runs[list[c]].side == side) {
			if (dist)
				dist[m] = dist[c];
			list[m++] = list[c];
		}
	return m;
}

static int tv_nearest_node(const vec3_t o, float range)
{
	int best = INVALID;
	float bd = range * range;
	for (int i = 0; i < numnodes; i++) {
		if (!nodes[i].inuse)
			continue;
		float dx = nodes[i].origin[0] - o[0], dy = nodes[i].origin[1] - o[1], dz = nodes[i].origin[2] - o[2];
		if (fabsf(dz) > 64)
			continue;
		float d = dx * dx + dy * dy + dz * dz;
		if (d < bd) {
			bd = d;
			best = i;
		}
	}
	return best;
}

// a small binary heap of (dist, node)
static int tv_heap_push(int *h, float *key, int n, int node, const float *dist)
{
	int i = n++;
	h[i] = node;
	key[i] = dist[node];
	while (i > 0) {
		int p = (i - 1) / 2;
		if (key[p] <= key[i])
			break;
		int th = h[p]; h[p] = h[i]; h[i] = th;
		float tk = key[p]; key[p] = key[i]; key[i] = tk;
		i = p;
	}
	return n;
}

static int tv_heap_pop(int *h, float *key, int n, int *node, float *k)
{
	*node = h[0];
	*k = key[0];
	n--;
	h[0] = h[n];
	key[0] = key[n];
	int i = 0;
	for (;;) {
		int l = 2 * i + 1, r = l + 1, m = i;
		if (l < n && key[l] < key[m]) m = l;
		if (r < n && key[r] < key[m]) m = r;
		if (m == i)
			break;
		int th = h[m]; h[m] = h[i]; h[i] = th;
		float tk = key[m]; key[m] = key[i]; key[i] = tk;
		i = m;
	}
	return n;
}

static void tv_build(int team, unsigned alive)
{
	if (numnodes <= 0)
		return;
	if (tv_team[team].n != numnodes) {
		free(tv_team[team].dist);
		free(tv_team[team].parent);
		tv_team[team].dist = malloc(sizeof(float) * numnodes);
		tv_team[team].parent = malloc(sizeof(short) * numnodes);
		tv_team[team].n = tv_team[team].dist && tv_team[team].parent ? numnodes : 0;
		if (!tv_team[team].n)
			return;
	}
	float *dist = tv_team[team].dist;
	short *parent = tv_team[team].parent;
	int edges = 0;
	for (int i = 0; i < numnodes; i++) {
		dist[i] = 1e9f;
		parent[i] = INVALID;
		edges += nodes[i].num_links;
	}
	int cap = edges + MAX_CLIENTS + 1;
	int *h = malloc(sizeof(int) * cap);
	float *key = malloc(sizeof(float) * cap);
	if (!h || !key) {
		free(h);
		free(key);
		return;
	}
	int hn = 0, sources = 0;
	for (int c = 1; c <= game.maxclients && c <= MAX_CLIENTS; c++) {
		if (!(alive & (1u << (c & 31))) || !tv_has_spawn[c])
			continue;
		int n = tv_nearest_node(tv_spawn[c], 256);
		if (n == INVALID || dist[n] == 0)
			continue;
		dist[n] = 0;
		hn = tv_heap_push(h, key, hn, n, dist);
		sources++;
	}
	while (hn > 0) {
		int u;
		float k;
		hn = tv_heap_pop(h, key, hn, &u, &k);
		if (k > dist[u])
			continue;
		for (int l = 0; l < nodes[u].num_links; l++) {
			int v = nodes[u].links[l].targetNode;
			if (v < 0 || v >= numnodes || !nodes[v].inuse)
				continue;
			float nd = dist[u] + Distance(nodes[u].origin, nodes[v].origin);
			if (nd < dist[v] && hn < cap) {
				dist[v] = nd;
				parent[v] = u;
				hn = tv_heap_push(h, key, hn, v, dist);
			}
		}
	}
	free(h);
	free(key);
	tv_team[team].alive = alive;
	tv_team[team].built_at = level.framenum;
	if (getenv("DN_POS"))   // THREAT temporary
		gi.dprintf("THREATBUILD %d team %d sources %d\n", (int)level.framenum, team, sources);
}

// once a frame: spawns taken at LIGHTS, the ways rebuilt as a team loses men
// (called from every bot's think, BOTLIB_ThreatUpdate)
static void tv_update(void)
{
	static int last_frame = -1;
	if (last_frame == level.framenum || !teamplay->value)
		return;
	last_frame = level.framenum;
	if (lights_camera_action > 0) {
		if (tv_lca_frame < 0) {
			tv_lca_frame = level.framenum;
			memset(tv_has_spawn, 0, sizeof(tv_has_spawn));
			km_round_at = level.framenum;     // the knowledge memory below: a new round
			memset(km_clear, 0, sizeof(km_clear));
			memset(km, 0, sizeof(km));        // (frame numbers start over with a map)
		}
		// each man where he first stands alive in the countdown (the
		// respawns land a frame or more after it starts)
		qboolean got = false;
		for (int c = 1; c <= game.maxclients && c <= MAX_CLIENTS; c++) {
			edict_t *e = g_edicts + c;
			if (!tv_has_spawn[c] && e->inuse && e->client && e->client->resp.team && e->solid != SOLID_NOT && e->health > 0 && e->deadflag == DEAD_NO   /* SOLID_TRIGGER in the countdown */) {
				tv_has_spawn[c] = true;
				VectorCopy(e->s.origin, tv_spawn[c]);
				got = true;
			}
		}
		if (got)
			tv_team[TEAM1].alive = tv_team[TEAM2].alive = ~0u;     // build again
	} else if (lights_camera_action <= 0)
		tv_lca_frame = -1;
	for (int t = TEAM1; t <= TEAM2; t++) {
		unsigned alive = 0;
		for (int c = 1; c <= game.maxclients && c <= MAX_CLIENTS; c++) {
			edict_t *e = g_edicts + c;
			if (e->inuse && e->client && e->client->resp.team == t && e->solid != SOLID_NOT && e->health > 0 && tv_has_spawn[c])
				alive |= 1u << (c & 31);
		}
		if (alive && alive != tv_team[t].alive)
			tv_build(t, alive);
	}
}

void BOTLIB_ThreatUpdate(void) { tv_update(); }

// the view to where the enemy comes from; *w its weight
static qboolean tv_view(edict_t *self, vec3_t ang, float *w)
{
	float base = gi.cvar("bot_spawnlook", "0.6", 0)->value;
	int me = self - g_edicts;
	tv_update();    // (before the checks: the spawns are taken in the countdown)
	const char *ab = getenv("DN_TV");      // A/B temporary: only this team looks along the enemy's way
	if (ab && self->client && self->client->resp.team != atoi(ab))
		return false;
	if (base <= 0 || !teamplay->value || me < 1 || me > MAX_CLIENTS || !self->client || !team_round_going)
		return false;
	int myteam = self->client->resp.team, enemy = myteam == TEAM1 ? TEAM2 : myteam == TEAM2 ? TEAM1 : 0;
	if (!enemy)
		return false;
	if (tv_team[enemy].n != numnodes || !tv_team[enemy].dist)
		return false;
	vec3_t eyes = { self->s.origin[0], self->s.origin[1], self->s.origin[2] + self->viewheight };
	if (level.framenum - tv_bot[me].at >= 5 || tv_bot[me].at > level.framenum) {
		tv_bot[me].at = level.framenum;
		tv_bot[me].ok = false;
		int n = tv_nearest_node(self->s.origin, 192);
		tv_bot[me].node = n;
		if (n != INVALID && tv_team[enemy].dist[n] < 1e8f && gi.cvar("bot_spawnlook_sight", "1", 0)->value > 0 &&
			(!getenv("DN_TVS") || atoi(getenv("DN_TVS")) == myteam)) {    // (DN_TVS: A/B temporary)
			// where he first comes into its sight: of the places in view
			// he reaches before he reaches it, the one he reaches soonest.
			// Along his way to here (below) a bot on a roof watched the
			// stairs behind it while he shot at it from the street
			static struct { float d; int i; } c[8192];
			int nc = 0;
			float mine = tv_team[enemy].dist[n];
			for (int i = 0; i < numnodes && nc < 8192; i++) {
				float di = tv_team[enemy].dist[i];
				if (di >= mine || di >= 1e8f || !nodes[i].inuse)
					continue;
				vec3_t p = { nodes[i].origin[0], nodes[i].origin[1], nodes[i].origin[2] + 22 };
				float dd = Distance(p, eyes);
				if (dd < 192 || dd > 2500 || !gi.inPVS(eyes, p))
					continue;
				c[nc].d = di;
				c[nc].i = i;
				nc++;
			}
			// the soonest first: a few passes of selection (traces stop at the first seen)
			for (int tries = 0; tries < 40 && nc > 0 && !tv_bot[me].ok; tries++) {
				int b = 0;
				for (int j = 1; j < nc; j++)
					if (c[j].d < c[b].d)
						b = j;
				int v = c[b].i;
				c[b] = c[--nc];
				vec3_t p = { nodes[v].origin[0], nodes[v].origin[1], nodes[v].origin[2] + 22 };
				trace_t tr = gi.trace(eyes, NULL, NULL, p, self, MASK_SOLID);
				if (tr.fraction >= 1) {
					VectorCopy(p, tv_bot[me].target);
					tv_bot[me].ok = true;
				}
			}
		}
		if (!tv_bot[me].ok && n != INVALID && tv_team[enemy].dist[n] < 1e8f) {
			// along his way to here, back toward his spawn: the farthest
			// point still in sight (not the ones at our feet)
			int seen = INVALID, k = 0, misses = 0;
			for (int v = tv_team[enemy].parent[n]; v != INVALID && k < TV_MAXCHAIN; v = tv_team[enemy].parent[v], k++) {
				vec3_t p = { nodes[v].origin[0], nodes[v].origin[1], nodes[v].origin[2] + 22 };
				if (Distance(p, eyes) < 128)
					continue;
				trace_t tr = gi.trace(eyes, NULL, NULL, p, self, MASK_SOLID);
				if (tr.fraction >= 1) {
					seen = v;
					misses = 0;
				} else if (seen != INVALID && ++misses >= 2)
					break;  // round the corner
			}
			if (seen != INVALID) {
				VectorSet(tv_bot[me].target, nodes[seen].origin[0], nodes[seen].origin[1], nodes[seen].origin[2] + 22);
				tv_bot[me].ok = true;
			}
		}
	}
	if (!tv_bot[me].ok)
		return false;
	vec3_t d;
	VectorSubtract(tv_bot[me].target, eyes, d);
	vectoangles(d, ang);
	if (ang[PITCH] > 180)
		ang[PITCH] -= 360;
	float fade = gi.cvar("bot_spawnlook_fade", "45", 0)->value;
	float secs = (float)current_round_length / HZ;
	float f = fade > 0 ? 1 - secs / fade : 1;
	*w = base * (f < 0.25f ? 0.25f : f > 1 ? 1 : f);
	return true;
}

// a view turned part way to the enemy's way in: unit vectors mixed by w
static void tv_mix(vec3_t ang, const vec3_t threat, float w)
{
	vec3_t a, b, m;
	AngleVectors(ang, a, NULL, NULL);
	AngleVectors(threat, b, NULL, NULL);
	for (int i = 0; i < 3; i++)
		m[i] = a[i] * (1 - w) + b[i] * w;
	if (VectorLength(m) < 1e-3f)
		VectorCopy(b, m);
	vectoangles(m, ang);
	if (ang[PITCH] > 180)
		ang[PITCH] -= 360;
}

void BOTLIB_LookField(edict_t *self, bot_input_t *bi, usercmd_t *ucmd)
{
	static cvar_t *bot_lookfield;
	int me = self - g_edicts;
	if (!bot_lookfield)
		bot_lookfield = gi.cvar("bot_lookfield", "1", 0);
	if (me < 1 || me > MAX_CLIENTS || !lf || bot_lookfield->value <= 0 || self->bot.see_enemies)
		return;
	vec3_t ang, threat;
	float tw = 0;
	qboolean heard = false;
	int hb = hurt_by_unseen(self);
	if (hb && hb <= KM_MAX && km[me][hb].at) {
		// hit from where it is not looking: round to where it came from
		vec3_t eyes = { self->s.origin[0], self->s.origin[1], self->s.origin[2] + self->viewheight }, dir;
		VectorSubtract(km[me][hb].o, eyes, dir);
		dir[2] += 22;
		vectoangles(dir, ang);
		if (ang[PITCH] > 180)
			ang[PITCH] -= 360;
		op_heard_at[me] = level.framenum + 1;      // (the flick)
		heard = true;
	}
	if (!heard)
		heard = op_heard(self, ang);
	if (!heard) {
		qboolean way = tv_view(self, threat, &tw);
		vec3_t known;
		float kw = 0;
		qboolean know = km_look(self, known, &kw);
		qboolean field, toward[2] = { false, false };
		if (gi.cvar("bot_lookmodes", "1", 0)->value > 0) {
			// one of the ways the players looked from here - sooner the
			// one toward the enemy's way in or a man known of, and then
			// that is the view: mixed with his direction it was neither
			float bias[2], bw[2];
			int nb = 0, iway = -1, iknow = -1;
			if (way) {
				iway = nb;
				bias[nb] = threat[YAW];
				bw[nb++] = tw;
			}
			if (know) {
				iknow = nb;
				bias[nb] = known[YAW];
				bw[nb++] = kw;
			}
			qboolean tw2[2] = { false, false };
			field = lf_pick(me, self->s.origin, lf_oct(self->velocity[0], self->velocity[1]), op_side_now(self), bias, bw, nb, ang, tw2);
			if (field && iway >= 0)
				toward[0] = tw2[iway];
			if (field && iknow >= 0)
				toward[1] = tw2[iknow];
		} else
			field = lf_view(self->s.origin, lf_oct(self->velocity[0], self->velocity[1]), op_side_now(self), ang);
		if (field && way) {
			if (!toward[0])
				tv_mix(ang, threat, tw);
		} else if (way)
			VectorCopy(threat, ang);
		if (know) {
			if (!field && !way)
				VectorCopy(known, ang);
			else if (!toward[1])
				tv_mix(ang, known, kw);
		} else if (!field && !way)
			return;
	}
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
	// (to steps it hears: round at once, as a player turns to them - the
	// turn limit after shapes it; the field's view, half the way a frame)
	if (BOTLIB_HandOn()) {
		// (the hand turns it: the whole of it asked, from the view asked before)
	} else {
	float ycap = heard ? 90 : 30;
	dy *= heard ? 0.8f : bot_lookfield->value * 0.5f;
	dp *= 0.5f;
	dy = dy > ycap ? ycap : dy < -ycap ? -ycap : dy;
	dp = dp > 10 ? 10 : dp < -10 ? -10 : dp;
	}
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
	float top = -1e9f;
	r->hurt = 0;
	for (int k = 1; k < r->n; k++) {
		const op_frame_t *a = &r->f[k - 1], *b = &r->f[k];
		float sp = sqrtf((float)(b->o[0] - a->o[0]) * (b->o[0] - a->o[0]) + (float)(b->o[1] - a->o[1]) * (b->o[1] - a->o[1])) * 10;
		run = sp >= DF_FAST && sp < 1200 ? run + 1 : 0;
		if (run > best)
			best = run;
		if ((a->flags & OPF_GROUND) && !(b->flags & OPF_GROUND) && b->o[2] > a->o[2])
			jumps++;
		// down from over 180 units above where it lands: some 540 u/s by
		// the landing, where falling damage starts (188 of free fall)
		if (!(b->flags & OPF_GROUND))
			top = max(top, max((float)a->o[2], (float)b->o[2]));
		else if (!(a->flags & OPF_GROUND)) {
			if (top - b->o[2] > 180)
				r->hurt = 1;
			top = -1e9f;
		}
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

// where a piece's first climb takes off: on the ground, then in the air
// till a landing more than 48 over the takeoff (no single jump does it)
/*
 * The ladders in the openings (285 of gangsta's 1600 go up one): the flows
 * leave them out, but an opening runs through them, and its feet and view
 * alone do not climb - the bot stood pushing at the foot until it was let
 * go. Found here, climbed by botlib_moves.c's ladder (op_ladder).
 */
static qboolean op_at_ladder(const op_frame_t *f)
{
	static const vec3_t mins = { -16, -16, -24 }, maxs = { 16, 16, 32 };
	for (int k = 0; k < 4; k++) {
		// from a unit back: his place is rounded to whole units here, and
		// against the ladder that is in it
		vec3_t d = { k == 0 ? 1 : k == 1 ? -1 : 0, k == 2 ? 1 : k == 3 ? -1 : 0, 0 }, o = { f->o[0], f->o[1], f->o[2] }, to;
		VectorMA(o, 4, d, to);
		VectorMA(o, -1, d, o);
		// (what it hits says ladder: the solid leaf it lies in does not, and
		// a trace for ladders alone finds none)
		trace_t tr = gi.trace(o, (float *)mins, (float *)maxs, to, NULL, MASK_PLAYERSOLID);
		if (tr.fraction < 1 && (tr.contents & CONTENTS_LADDER))
			return true;
	}
	return false;
}

static void op_tag_ladders(void)
{
	int n = 0, pieces = 0;
	for (int i = 0; i < op.nopen; i++) {
		op_run_t *r = &op.runs[i];
		int c = 0;
		memset(r->lad, 0, sizeof(r->lad));
		for (int k = 1; k < r->n && c < 2; ) {
			if (r->f[k].flags & OPF_GROUND) {
				k++;
				continue;
			}
			int e = k, on = -1, off = -1;       // a time off the ground
			while (e < r->n && !(r->f[e].flags & OPF_GROUND))
				e++;
			// (a climb is more than a jump goes up: no trace for the rest)
			if (r->f[min(e, r->n - 1)].o[2] - r->f[k - 1].o[2] > 56)
				for (int j = k; j < e; j++)
					if (op_at_ladder(&r->f[j])) {
						if (on < 0)
							on = j;
						off = j;
					}
			if (on >= 0 && off - on >= 3 && r->f[off].o[2] - r->f[on].o[2] > 40 && e < r->n) {
				r->lad[c][0] = on;
				r->lad[c][1] = off;
				r->lad[c][2] = e;
				c++;
				n++;
			}
			k = e;
		}
		pieces += c > 0;
	}
	gi.dprintf("op ladders: %d in %d of %d openings\n", n, pieces, op.nopen);
}

static void op_tag_climbs(void)
{
	int n = 0;
	for (int i = 0; i < op.count; i++) {
		op_run_t *r = &op.runs[i];
		r->climb_t = -1;
		for (int k = 0; k + 1 < r->n && r->climb_t < 0; k++) {
			if (!(r->f[k].flags & OPF_GROUND) || (r->f[k + 1].flags & OPF_GROUND))
				continue;
			int j = k + 1;
			while (j < r->n && !(r->f[j].flags & OPF_GROUND) && j - k < 25)
				j++;
			if (j < r->n && (r->f[j].flags & OPF_GROUND) && r->f[j].o[2] - r->f[k].o[2] > 48)
				r->climb_t = k;
			k = j - 1;
		}
		n += r->climb_t >= 0;
	}
	gi.dprintf("op climbs: %d of %d pieces climb\n", n, op.count);
}

static void op_rate_all(void)
{
	op_tag_climbs();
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
// - and not one with a fall that hurts: players take those drops seldom
// (a damaging fall survived 0.067 a minute each, 64 gangsta demos), the
// bots replaying them four times as often (0.285, 11 Dec 2026)
static qboolean op_allowed(edict_t *self, int i)
{
	static cvar_t *safe;
	if (!safe)
		safe = gi.cvar("bot_fallsafe", "1", 0);
	if (op.runs[i].hurt && safe->value > 0)
		return false;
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
	// the harder half; from skill 9 the hardest third
	float mid = lo + (hi - lo) * (BOTLIB_SkillLevel(self) >= 9 ? 0.66f : 0.5f);
	int m = 0;
	for (int c = 0; c < n; c++)
		if (op.runs[list[c]].diff >= mid) {
			if (dist)
				dist[m] = dist[c];
			list[m++] = list[c];
		}
	return m;
}

/*
 * Roles. In a round's first seconds players split up: rushers go at the
 * enemy as fast as they can, a holder goes to where he expects the enemy's
 * rushers and waits, a sniper takes high ground or a long view and stays
 * back; in 4 v 4 mostly three rushing the same way, or two and a holder.
 * After 10 s or so few are left, and the rest converge on where the enemy
 * is known to be (the knowledge memory: what teammates saw and heard).
 * Each opening is rated by what its player did: a sniper rifle, or how
 * fast he gained on the enemy's spawn along the nav graph over the first
 * 10 s from LIGHTS (the countdown is walked) (bot_role_rush, 150 u/s: a rusher; 78% of the non-snipers' openings). Each team gets a
 * mix at LIGHTS: snipers are who carry the rifle; of the rest, one holds
 * with the chance bot_role_hold (0.5), the others rush - the same way
 * as the first of them. The roles count for bot_role_time (12 s) of
 * the round.
 */
static float *role_dist[OP_SIDES];

static void role_dijkstra(const vec3_t src, float *dist)
{
	int edges = 0;
	for (int i = 0; i < numnodes; i++) {
		dist[i] = 1e9f;
		edges += nodes[i].num_links;
	}
	int n0 = tv_nearest_node(src, 256);
	if (n0 == INVALID)
		return;
	int cap = edges + 2;
	int *h = malloc(sizeof(int) * cap);
	float *key = malloc(sizeof(float) * cap);
	if (!h || !key) {
		free(h);
		free(key);
		return;
	}
	int hn = 0;
	dist[n0] = 0;
	hn = tv_heap_push(h, key, hn, n0, dist);
	while (hn > 0) {
		int u;
		float k;
		hn = tv_heap_pop(h, key, hn, &u, &k);
		if (k > dist[u])
			continue;
		for (int l = 0; l < nodes[u].num_links; l++) {
			int v = nodes[u].links[l].targetNode;
			if (v < 0 || v >= numnodes || !nodes[v].inuse)
				continue;
			float nd = dist[u] + Distance(nodes[u].origin, nodes[v].origin);
			if (nd < dist[v] && hn < cap) {
				dist[v] = nd;
				hn = tv_heap_push(h, key, hn, v, dist);
			}
		}
	}
	free(h);
	free(key);
}

static float role_d(int side, const op_frame_t *f)
{
	vec3_t o;
	VectorSet(o, f->o[0], f->o[1], f->o[2]);
	int n = tv_nearest_node(o, 256);
	return n == INVALID ? -1 : role_dist[side][n];
}

static void op_rate_roles(void)
{
	if (numnodes <= 0)
		return;
	for (int i = 0; i < op.nsides; i++) {
		free(role_dist[i]);
		role_dist[i] = malloc(sizeof(float) * numnodes);
		if (role_dist[i])
			role_dijkstra(op.side[i], role_dist[i]);
	}
	float rush = gi.cvar("bot_role_rush", "150", 0)->value;
	int count[4] = { 0 }, hist[8] = { 0 }, why[3] = { 0 };
	for (int i = 0; i < op.nopen; i++) {
		op_run_t *r = &op.runs[i];
		r->role = OPR_NONE;
		if (r->wc == 1)
			r->role = OPR_SNIPE;
		else if (!(r->side >= 0 && r->side < op.nsides && role_dist[(int)r->side]))
			why[0]++;
		else if (r->n <= 20)
			why[1]++;
		else {
			int a = 0, b = min(100, r->n - 1);
			float da = role_d(r->side, &r->f[a]), db = role_d(r->side, &r->f[b]);
			if (da >= 0 && db >= 0 && da < 1e8f && db < 1e8f) {
				float rate = (da - db) / ((b - a) / 10.0f);
				r->role = rate >= rush ? OPR_RUSH : OPR_HOLD;
				hist[Q_clip((int)(rate / 50) + 2, 0, 7)]++;
			} else
				why[2]++;
		}
		count[r->role]++;
	}
	gi.dprintf("op roles: %d rush, %d hold, %d sniper, %d unknown; gain on the enemy spawn (u/s) <-50:%d <0:%d <50:%d <100:%d <150:%d <200:%d <250:%d more:%d; unknown: no side %d, short %d, off the graph %d (sides %d)\n",
		count[OPR_RUSH], count[OPR_HOLD], count[OPR_SNIPE], count[OPR_NONE], hist[0], hist[1], hist[2], hist[3], hist[4], hist[5], hist[6], hist[7], why[0], why[1], why[2], op.nsides);
}

// the team's mix this round: who holds, and where its rushers go
static struct {
	int     t0;
	int     holders;        // still to be given out
	vec3_t  rush_end;
	qboolean has_rush_end;
} role_team[3];

static int op_role_pick(edict_t *self, int me, int t0)
{
	int team = self->client ? self->client->resp.team : 0;
	if (team < 1 || team > 2)
		return OPR_NONE;
	if (role_team[team].t0 != t0) {
		role_team[team].t0 = t0;
		role_team[team].holders = random() < gi.cvar("bot_role_hold", "0.5", 0)->value ? 1 : 0;
		role_team[team].has_rush_end = false;
	}
	if (op_wclass(self) == 1)
		return OPR_SNIPE;
	if (role_team[team].holders > 0) {
		role_team[team].holders--;
		return OPR_HOLD;
	}
	return OPR_RUSH;
}

// its role, while roles count (the round's first bot_role_time seconds)
static int op_role(edict_t *self)
{
	int me = self - g_edicts;
	if (me < 1 || me > MAX_CLIENTS || !op_bot[me].role)
		return OPR_NONE;
	if (gi.cvar("bot_roles", "1", 0)->value <= 0)
		return OPR_NONE;
	if (current_round_length > gi.cvar("bot_role_time", "12", 0)->value * HZ)
		return OPR_NONE;
	if (op_bot[me].role_switch_at && level.framenum >= op_bot[me].role_switch_at) {
		op_bot[me].role = op_bot[me].role == OPR_RUSH ? OPR_HOLD : OPR_RUSH;
		op_bot[me].role_switch_at = 0;
		if (getenv("DN_OP"))    // ROLE temporary
			gi.dprintf("ROLESWITCH %d c%d to %d\n", (int)level.framenum, me, op_bot[me].role);
	}
	return op_bot[me].role;
}

// the openings of its role, and a rusher after the first goes his way
static int op_by_role(edict_t *self, int me, int *list, int n, int role)
{
	if (n < 2 || role == OPR_NONE || gi.cvar("bot_roles", "1", 0)->value <= 0)
		return n;
	int m = 0;
	for (int c = 0; c < n; c++)
		if (op.runs[list[c]].role == role || (role == OPR_RUSH && op.runs[list[c]].role == OPR_NONE))
			m++;
	if (m) {
		m = 0;
		for (int c = 0; c < n; c++)
			if (op.runs[list[c]].role == role || (role == OPR_RUSH && op.runs[list[c]].role == OPR_NONE))
				list[m++] = list[c];
		n = m;
	}
	int team = self->client->resp.team;
	if (role == OPR_RUSH && team >= 1 && team <= 2 && role_team[team].has_rush_end && n > 1) {
		// the nearer half to where the first rusher's ends
		static float d[OP_MAX_RUNS];
		float lo = 1e9f, hi = 0;
		for (int c = 0; c < n; c++) {
			const op_run_t *r = &op.runs[list[c]];
			vec3_t e;
			VectorSet(e, r->f[r->n - 1].o[0], r->f[r->n - 1].o[1], r->f[r->n - 1].o[2]);
			d[c] = Distance(e, role_team[team].rush_end);
			lo = min(lo, d[c]);
			hi = max(hi, d[c]);
		}
		float cut = (lo + hi) / 2;
		m = 0;
		for (int c = 0; c < n; c++)
			if (d[c] <= cut)
				list[m++] = list[c];
		n = m ? m : n;
	}
	return n;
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
	op_tag_ladders();
	op_rate_roles();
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
/*
 * Walking off a ledge with a drop under it that hurts (over 180 units:
 * some 540 u/s by the landing): the replayed piece's way, not the bot's -
 * the player went round, or jumped, or was shot down (players survive a
 * damaging fall 0.067 times a minute, the bots replaying them did 0.24,
 * 11 Dec 2026: most at a piece's seam, the fall in neither piece). Not
 * when the piece jumps there: a gap jumped is no fall.
 */
static qboolean op_ledge(edict_t *self, const op_run_t *r, int t)
{
	static cvar_t *safe;
	if (!safe)
		safe = gi.cvar("bot_fallsafe", "1", 0);
	if (safe->value <= 0 || !self->groundentity)
		return false;
	float hv = sqrtf(self->velocity[0] * self->velocity[0] + self->velocity[1] * self->velocity[1]);
	if (hv < 80)
		return false;
	for (int j = t; j <= t + 3 && j + 1 < r->n; j++)
		if (!(r->f[j + 1].flags & OPF_GROUND) && r->f[j + 1].o[2] > r->f[j].o[2])
			return false;   // his jump
	vec3_t ahead, down;
	VectorCopy(self->s.origin, ahead);
	ahead[0] += self->velocity[0] * 0.15f;
	ahead[1] += self->velocity[1] * 0.15f;
	trace_t tr = gi.trace(self->s.origin, self->mins, self->maxs, ahead, self, MASK_PLAYERSOLID);
	if (tr.fraction < 1)
		return false;       // a wall first
	VectorCopy(ahead, down);
	down[2] -= 190;
	tr = gi.trace(ahead, self->mins, self->maxs, down, self, MASK_PLAYERSOLID | CONTENTS_WATER | CONTENTS_SLIME | CONTENTS_LAVA);
	return tr.fraction == 1 && !tr.startsolid;
}

/*
 * Running the opening on through a sighting, firing as it goes - but not
 * the magazine out: past bot_openmag (0.5) of it spent, it holds the rest
 * for where the run ends and the fight is
 */
qboolean BOTLIB_OpenFireHold(edict_t *self)
{
	int me = self - g_edicts;
	if (me < 1 || me > MAX_CLIENTS || !self->bot.see_enemies || !op_bot[me].commit || op_bot[me].run < 0 || op_bot[me].run >= op.nopen ||
		!BOTLIB_OpeningActive(self) || !self->client->weapon)
		return false;
	gclient_t *cl = self->client;
	int rds, max;
	switch (cl->weapon->typeNum) {
	case M4_NUM: rds = cl->m4_rds; max = cl->m4_max; break;
	case MP5_NUM: rds = cl->mp5_rds; max = cl->mp5_max; break;
	case MK23_NUM: rds = cl->mk23_rds; max = cl->mk23_max; break;
	case DUAL_NUM: rds = cl->dual_rds; max = cl->dual_max; break;
	case M3_NUM: rds = cl->shot_rds; max = cl->shot_max; break;
	case HC_NUM: rds = cl->cannon_rds; max = cl->cannon_max; break;
	case SNIPER_NUM: rds = cl->sniper_rds; max = cl->sniper_max; break;
	default: return false;
	}
	return max > 0 && rds <= max * (1 - gi.cvar("bot_openmag", "0.5", 0)->value);
}

static byte fl_goal[MAX_CLIENTS + 1];   // (tentative; defined with fl_why below)
// he came at his climb hopping: off the ground within 0.6 s before its takeoff
static qboolean op_hops_in(const op_run_t *r)
{
	if (r->climb_t < 0)
		return false;
	for (int j = max(r->climb_t - 6, 0); j < r->climb_t; j++)
		if (!(r->f[j].flags & OPF_GROUND))
			return true;
	return false;
}

static qboolean op_play_on(edict_t *self, int me, const op_run_t *r, int t)
{
	if (self->health < op_bot[me].hp)
		op_bot[me].hurt_at = level.framenum;
	op_bot[me].hp = self->health;
	if (!self->bot.see_enemies) {
		op_bot[me].seen_at = 0;
		// hit by a man it does not see: no playing on, the player's view
		// (and its back to him) with it. Shot at: off the spot - but a
		// round's opening runs on, it is moving
		if (op_bot[me].plan_n && shy_of(self))
			return true;        // on its way round to a sniper: not stopped for his shots
		if (self->groundentity && (hurt_by_unseen(self) || (op_bot[me].run >= op.nopen && (dodge_on(self) || peek_on(self)))))
			return false;
		return true;
	}
	if (!op_bot[me].seen_at) {
		op_bot[me].seen_at = level.framenum;
		op_bot[me].commit = random() < gi.cvar("bot_opencommit", "0.7", 0)->value;
	}
	/*
	 * A sighting's first moment changes nothing ("bot_seegrace", 0.3 s):
	 * of 1422 sightings that broke a piece 34% were over within 0.3 s, a
	 * shot fired in 19% of those - a man crossing a gap - and the route,
	 * the opening or the climb the piece was went with it (the next piece
	 * is another). A player has not reacted by then either. Not when just
	 * hit, or with him near (bot_keepnear).
	 */
	{
		float grace = gi.cvar("bot_seegrace", "0.3", 0)->value;
		// (a piece with somewhere to go - the round's opening, a climb's:
		// for every piece the bots' stops read less like the players')
		if (grace > 0 && (op_bot[me].run < op.nopen || fl_goal[me] == 15 || gi.cvar("bot_seegrace_all", "0", 0)->value > 0) &&
			level.framenum - op_bot[me].seen_at < grace * HZ && level.framenum - op_bot[me].hurt_at >= HZ &&
			!(self->enemy && self->enemy->inuse && Distance(self->s.origin, self->enemy->s.origin) < gi.cvar("bot_keepnear", "384", 0)->value))
			return true;
	}
	// the round's opening, the way it chose at LIGHTS: run on to its end
	// through a sighting, firing as it goes, with the chance
	// bot_opencommit (0.7) a sighting - or stop short and fight him - but
	// not when just hit, or with him on it (bot_keepnear, 384)
	if (op_bot[me].run >= 0 && op_bot[me].run < op.nopen && op_bot[me].commit && level.framenum - op_bot[me].hurt_at >= HZ &&
		!(self->enemy && self->enemy->inuse && Distance(self->s.origin, self->enemy->s.origin) < gi.cvar("bot_keepnear", "384", 0)->value))
		return true;
	// a climb just ahead or under way (a double jump up onto a box or a
	// roof): finished first, the aim on him meanwhile - 26 of the 54
	// climbing pieces let go before their climb were let go at a sighting,
	// mostly by the rifles' crouch just below, and the bots climbed half
	// as often as the players. Not when just hit, or with him close.
	if (r->climb_t >= 0 && t >= r->climb_t - 15 && t <= r->climb_t + 25 && gi.cvar("bot_climbkeep", "1", 0)->value > 0 &&
		level.framenum - op_bot[me].hurt_at >= HZ && !(self->enemy && self->enemy->inuse && Distance(self->s.origin, self->enemy->s.origin) < 256))
		return true;
	// an M4 or MP5: down and fight, as players do with one - played on, the
	// bots hopped through the players' openings with a man in sight
	// (botlib_ai.c crouches them and holds the fire in the air). Let go on
	// the way down: a hop chain jumps again the moment it lands, inside
	// the frame, so the bot is never seen on the ground
	int tn = self->client && self->client->weapon ? self->client->weapon->typeNum : 0;
	if ((tn == M4_NUM || tn == MP5_NUM) && gi.cvar("bot_riflecrouch", "1", 0)->value > 0) {
		if (self->groundentity)
			return false;
		// on the way down - but only onto a floor just under it: let go
		// over a gap between roofs, it fell in, hurt (most of the bots'
		// damaging falls, 11 Dec 2026); there the piece flies it over
		if (self->velocity[2] < 0) {
			vec3_t down = { self->s.origin[0], self->s.origin[1], self->s.origin[2] - 64 };
			trace_t tr = gi.trace(self->s.origin, self->mins, self->maxs, down, self, MASK_PLAYERSOLID);
			if (tr.fraction < 1)
				return false;
		}
	}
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

static void op_let_go(edict_t *self, int me, const char *why);
// FLWHY temporary: why a bot is on no piece this frame, and what set its wait
static struct { int run, t0; } climb_tried[MAX_CLIENTS + 1];
static byte fl_why[MAX_CLIENTS + 1], fl_wait[MAX_CLIENTS + 1], fl_goal[MAX_CLIENTS + 1];
int BOTLIB_FlowWhy(int me) { return fl_why[me]; }
int BOTLIB_FlowGoal(int me) { return fl_goal[me]; }

// Off the track near its climb: the climb handed to the nav graph - the
// path to where the player landed goes by the players' jump link there,
// and the move code plans that jump (a bot off the player's line cannot
// replay his jump, but the planner finds one from where it is). The
// pieces wait meanwhile.
static void op_climb_handoff(edict_t *self, int me, const op_run_t *r, int t)
{
	if (r->climb_t < 0 || t < r->climb_t - 15 || t > r->climb_t + 3 || gi.cvar("bot_climbhand", "1", 0)->value <= 0)
		return;
	int j = r->climb_t + 1;
	while (j < r->n && !(r->f[j].flags & OPF_GROUND))
		j++;
	if (j >= r->n)
		return;
	vec3_t land;
	op_origin(&r->f[j], land);
	int node = tv_nearest_node(land, 96);
	if (node == INVALID || !BOTLIB_CanGotoNode(self, node, false))
		return;
	self->bot.goal_node = node;
	self->bot.state = BOT_MOVE_STATE_MOVE;
	op_bot[me].retry_at = level.framenum + 3 * HZ;
	fl_wait[me] = fl_goal[me] = 8;
	if (getenv("DN_OP"))    // CLIMB temporary
		gi.dprintf("CLIMBHAND %d c%d node %d land %.0f %.0f %.0f from z %.0f\n", (int)level.framenum, me, node, land[0], land[1], land[2], self->s.origin[2]);
}

/*
 * Hard jumps chained: players who take one of the map's hardest jumps
 * often go on into the next (a route over the roofs is jump after jump).
 * A bot that has just made one - a learned jump rated bot_hardchain_diff
 * (0.8) or harder, or a piece of that rating with a double jump played
 * past its climb - keeps, with the chance bot_hardchain (0.6), only the
 * pieces with a double jump rated 0.6 and up for its next choice, for
 * bot_hardchain_time (4 s); every hard one made starts the time again,
 * so a chain keeps going while there is a next one to take
 */
static int hard_at[MAX_CLIENTS + 1];

void BOTLIB_NoteHardJump(edict_t *self)
{
	int me = self - g_edicts;
	if (me >= 1 && me <= MAX_CLIENTS)
		hard_at[me] = level.framenum;
}

static int op_by_chain(edict_t *self, int me, int *list, float *dist, int n)
{
	float p = gi.cvar("bot_hardchain", "0.6", 0)->value;
	if (n < 2 || p <= 0 || !hard_at[me] || level.framenum - hard_at[me] > gi.cvar("bot_hardchain_time", "4", 0)->value * HZ ||
		level.framenum < hard_at[me])
		return n;
	if (op_bot[me].chain_roll != hard_at[me]) {
		op_bot[me].chain_roll = hard_at[me];     // one roll per jump made
		op_bot[me].chain_on = random() < p;
	}
	if (!op_bot[me].chain_on)
		return n;
	int m = 0;
	for (int c = 0; c < n; c++)
		if (op.runs[list[c]].dj > 0 && op.runs[list[c]].diff >= 0.6f) {
			if (dist)
				dist[m] = dist[c];
			list[m++] = list[c];
		}
	if (!m)
		return n;
	if (getenv("DN_OP"))    // CHAIN temporary
		gi.dprintf("CHAIN %d c%d %d of %d\n", (int)level.framenum, me, m, n);
	return m;
}

static void op_let_go(edict_t *self, int me, const char *why)
{
	op_bot[me].plan_j = 0;
	{
		const op_run_t *r = &op.runs[op_bot[me].run];
		int t = op_time(op_bot[me].t0);
		if (strcmp(why, "nolaunch") && r->dj > 0 && r->diff >= gi.cvar("bot_hardchain_diff", "0.8", 0)->value &&
			(r->climb_t >= 0 ? t > r->climb_t + 5 : t > r->n / 2) && IS_ALIVE(self)) {
			BOTLIB_NoteHardJump(self);
			if (getenv("DN_OP"))    // CHAIN temporary
				gi.dprintf("HARDMADE %d c%d diff %.2f\n", (int)level.framenum, me, r->diff);
		}
	}
	if (getenv("DN_OP"))    // OP temporary
		gi.dprintf("OPEND %d c%d run %d t %d of %d why %s flow %d climb %d\n", (int)level.framenum, me, op_bot[me].run, op_time(op_bot[me].t0), op.runs[op_bot[me].run].n, why, op_bot[me].run >= op.nopen, op.runs[op_bot[me].run].climb_t);
	qboolean was_flow = op_bot[me].run >= op.nopen;
	if (!strcmp(why, "nolaunch")) {
		// none from here again for a while: a bot stood on a start took its
		// pieces up and let them go every frame, 550-750 times, frozen
		// (10 Dec 2026)
		VectorCopy(self->s.origin, op_bot[me].bad_at);
		op_bot[me].bad_until = level.framenum + 3 * HZ;
	}
	pl_end(self, me, why);
	BOTLIB_LadderEnd(self);
	op_bot[me].run = -1;
	op_bot[me].lost = op_bot[me].resync = op_bot[me].lad = 0;
	// players' movement first: the next piece at once (the bot library's
	// paths are only for where there is none)
	op_bot[me].retry_at = level.framenum + (was_flow ? 1 : FL_RETRY * HZ / 10);
	fl_wait[me] = 6;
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
	// its role this round, opening or not
	op_bot[me].role = op_role_pick(self, me, t0);
	op_bot[me].role_t0 = t0;
	op_bot[me].perch_until = op_bot[me].perch_rest = 0;
	op_bot[me].push_from = op_bot[me].push_checked = 0;
	// a rusher may stop and hold, a holder go: 4-10 s after ACTION
	op_bot[me].role_switch_at = 0;
	if ((op_bot[me].role == OPR_RUSH || op_bot[me].role == OPR_HOLD) && random() < gi.cvar("bot_role_switch", "0.25", 0)->value)
		op_bot[me].role_switch_at = t0 + (41 + 40 + rand() % 61) * HZ / 10;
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
	nc = op_by_side(self, cand, NULL, nc, gi.cvar("bot_sidepaths", "1", 0)->value);
	nc = op_by_weapon(self, cand, NULL, nc);
	nc = op_by_role(self, me, cand, nc, op_bot[me].role);
	nc = op_by_skill(self, cand, NULL, nc);
	int pick = cand[rand() % nc];
	op_taken_at[pick] = t0;
	{
		int team = self->client->resp.team;
		if (op_bot[me].role == OPR_RUSH && team >= 1 && team <= 2 && !role_team[team].has_rush_end) {
			const op_run_t *r = &op.runs[pick];
			VectorSet(role_team[team].rush_end, r->f[r->n - 1].o[0], r->f[r->n - 1].o[1], r->f[r->n - 1].o[2]);
			role_team[team].has_rush_end = true;
		}
		if (getenv("DN_OP"))    // ROLE temporary
			gi.dprintf("ROLE %d c%d team %d role %d run role %d\n", (int)level.framenum, me, team, op_bot[me].role, op.runs[pick].role);
	}
	op_bot[me].run = pick;
	if (getenv("DN_OP"))    // DIFF temporary
		gi.dprintf("DIFF %d c%d %.2f dj %d fast %d skill %.1f wc %d/%d\n", (int)level.framenum, me, op.runs[pick].diff, op.runs[pick].dj, op.runs[pick].fast, self->bot.skill.overall, op.runs[pick].wc, op_wclass(self));
	op_bot[me].t0 = t0;
	op_bot[me].lost = op_bot[me].resync = 0;
	op_bot[me].lad = op_bot[me].lad_done = 0;
	// (a walk to a piece's start the last round ended in: left set, it let
	// the opening go "approach" in the frame it was chosen - 23-27% of all
	// the openings chosen, 168 of 681 in nine games, the round then begun
	// on the bot library's paths)
	op_bot[me].approach = false;
	BOTLIB_LadderEnd(self);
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

// VIEW temporary: how far the view reaches before something solid -
// the players' (their pieces, once) and the bots' (every half second)
static float view_clear(const vec3_t eye, float yaw, float pitch, edict_t *skip)
{
	vec3_t ang = { Q_clipf(pitch, -60, 60), yaw, 0 }, fwd, end;
	AngleVectors(ang, fwd, NULL, NULL);
	VectorMA(eye, 2048, fwd, end);
	trace_t tr = gi.trace((float *)eye, NULL, NULL, end, skip, MASK_SOLID);
	return tr.fraction * 2048;
}

/*
 * Not staring at a wall. Players look out, along the ways a man can
 * come: their view reaches under 64 units 6% of the time, the bots' 17%
 * (31% stood still) - the player's view replayed from a step off his
 * place, the look toward a man heard or toward the enemy's ways taken in
 * a straight line through the walls, the bot library's look at the next
 * node. Out of a fight, a view stopped under bot_wallview (96) for 0.3 s
 * turns, as a mouse turns, to the open way nearest the bearing of the
 * likeliest enemy (a known place, else a spawn) - the doorway he would
 * come through.
 */
static struct { int frames, at; float yaw, last; qboolean on, back; } offwall[MAX_CLIENTS + 1];

// the view's turn from the incoming one to out, and the keys with it
static void offwall_set(edict_t *self, bot_input_t *bi, usercmd_t *ucmd, float out, float p0)
{
	if (ucmd) {
		// keys already made for the incoming view: turned with it, the same push
		vec3_t a0 = { 0, bi->viewangles[YAW], 0 }, a1 = { 0, out, 0 }, f0, r0, f1, r1, wish;
		AngleVectors(a0, f0, r0, NULL);
		AngleVectors(a1, f1, r1, NULL);
		for (int i = 0; i < 3; i++)
			wish[i] = f0[i] * ucmd->forwardmove + r0[i] * ucmd->sidemove;
		ucmd->forwardmove = DotProduct(wish, f1);
		ucmd->sidemove = DotProduct(wish, r1);
	}
	bi->viewangles[YAW] = anglemod(out);
	bi->viewangles[PITCH] = p0 * 0.6f;
}

void BOTLIB_ViewOffWall(edict_t *self, bot_input_t *bi, usercmd_t *ucmd)
{
	int me = self - g_edicts;
	float near = gi.cvar("bot_wallview", "96", 0)->value;
	if (me < 1 || me > MAX_CLIENTS || near <= 0 || !self->client || self->bot.see_enemies || self->health <= 0) {
		if (me >= 1 && me <= MAX_CLIENTS)
			offwall[me].on = offwall[me].back = false;
		return;
	}
	if (offwall[me].at != level.framenum - 1)
		offwall[me].on = offwall[me].back = false;     // a frame missed: start over
	offwall[me].at = level.framenum;
	vec3_t eye = { self->s.origin[0], self->s.origin[1], self->s.origin[2] + self->viewheight };
	float p0 = bi->viewangles[PITCH] > 180 ? bi->viewangles[PITCH] - 360 : bi->viewangles[PITCH];
	float in = bi->viewangles[YAW];
	qboolean in_clear = view_clear(eye, in, p0, self) >= near;
	if (offwall[me].on || offwall[me].back) {
		// turned off the wall: held there while the incoming view still
		// faces one, then turned back to it as a mouse turns
		float want = in_clear ? in : offwall[me].yaw;
		offwall[me].back = in_clear;
		float turn = Q_clipf(anglemod(want - offwall[me].last + 180) - 180, -40, 40);
		offwall[me].last = anglemod(offwall[me].last + turn);
		if (in_clear && fabsf(anglemod(in - offwall[me].last + 180) - 180) < 5) {
			offwall[me].on = offwall[me].back = false;
			offwall[me].frames = 0;
			return;
		}
		offwall_set(self, bi, ucmd, offwall[me].last, p0);
		return;
	}
	if (in_clear) {
		offwall[me].frames = 0;
		return;
	}
	if (++offwall[me].frames < 3)
		return;
	// the way to look: open, and nearest the enemy's bearing
	vec3_t tg[KM_MAX];
	qboolean guess;
	int ntg = km_targets(self, tg, KM_MAX, &guess);
	float bear = in, bd = 1e9f;
	for (int i = 0; i < ntg; i++) {
		float d = Distance(tg[i], self->s.origin);
		if (d < bd) {
			bd = d;
			bear = RAD2DEG(atan2f(tg[i][1] - self->s.origin[1], tg[i][0] - self->s.origin[0]));
		}
	}
	float best = -1e9f, by = in;
	for (int k = 0; k < 16; k++) {
		float y = bear + k * 22.5f;
		float c = view_clear(eye, y, 0, self);
		if (c < near * 2)
			continue;
		float off = fabsf(anglemod(y - bear + 180) - 180);
		float sc = min(c, 1024.0f) / 1024 + cosf(DEG2RAD(off));
		if (sc > best) {
			best = sc;
			by = y;
		}
	}
	offwall[me].frames = 0;
	if (best < -1e8f)
		return;     // shut in on every side: as it is
	offwall[me].yaw = by;
	offwall[me].on = true;
	offwall[me].back = false;
	float turn = Q_clipf(anglemod(by - in + 180) - 180, -40, 40);
	offwall[me].last = anglemod(in + turn);
	offwall_set(self, bi, ucmd, offwall[me].last, p0);
}

void BOTLIB_ViewProbe(edict_t *self)
{
	static int players_done = -1;
	if (!getenv("DN_VIEW"))
		return;
	if (players_done != op.count && op.count > 0) {
		players_done = op.count;
		int h[6] = { 0 }, n = 0;
		for (int i = 0; i < op.count; i += 3)
			for (int k = 0; k < op.runs[i].n; k += 10) {
				const op_frame_t *f = &op.runs[i].f[k];
				vec3_t eye = { f->o[0], f->o[1], f->o[2] + 22 };
				float d = view_clear(eye, f->yaw * 0.1f, f->pitch * 0.1f, NULL);
				h[d < 32 ? 0 : d < 64 ? 1 : d < 128 ? 2 : d < 256 ? 3 : d < 512 ? 4 : 5]++;
				n++;
			}
		gi.dprintf("VIEWPLAYERS n %d <32 %d <64 %d <128 %d <256 %d <512 %d more %d\n", n, h[0], h[1], h[2], h[3], h[4], h[5]);
	}
	if ((level.framenum + (self - g_edicts)) % 5 || !team_round_going || lights_camera_action > 0 || self->health <= 0 || self->solid == SOLID_NOT)
		return;
	vec3_t eye = { self->s.origin[0], self->s.origin[1], self->s.origin[2] + self->viewheight };
	float d = view_clear(eye, self->client->v_angle[YAW], self->client->v_angle[PITCH], self);
	int me = self - g_edicts;
	gi.dprintf("VIEW %d c%d clear %.0f src %s%d see %d speed %.0f\n", (int)level.framenum, me, d,
		BOTLIB_MoveActive(self) ? "move" : BOTLIB_OpeningActive(self) ? (op_bot[me].run >= op.nopen ? "flow" : "opening") : BOTLIB_FightActive(self) ? "fight" : "botlib",
		BOTLIB_OpeningActive(self) ? op_bot[me].view_src : 0, self->bot.see_enemies, VectorLength(tv(self->velocity[0], self->velocity[1], 0)));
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

/*
 * Pushing together. With the numbers - more of them alive than of the
 * enemy (the kill feed tells everyone), or more of them near a foe than
 * he has near him (by what the team saw and heard, never where he is) -
 * the team goes at him at once: holders and the rest hunt, snipers half
 * the time, and every pusher on the same foe (the known one nearest the
 * team's middle), so they arrive together. Weighed every half second;
 * bot_push (0.85) is the chance a bot joins when it could.
 */
#define PUSH_NEAR_MINE  900     // teammates this near the foe count with the push
#define PUSH_NEAR_THEIRS 600    // his teammates this near him count against it

static int team_alive(int team)
{
	int n = 0;
	for (int c = 1; c <= game.maxclients; c++) {
		edict_t *e = g_edicts + c;
		if (e->inuse && e->client && e->client->resp.team == team && e->solid != SOLID_NOT && e->health > 0)
			n++;
	}
	return n;
}

static qboolean op_push(edict_t *self, int me)
{
	if (level.framenum - op_bot[me].push_checked < HZ / 2)
		return op_bot[me].push_from != 0;
	op_bot[me].push_checked = level.framenum;
	int team = self->client ? self->client->resp.team : 0;
	float chance = gi.cvar("bot_push", "0.85", 0)->value;
	qboolean was = op_bot[me].push_from != 0;
	if (team < 1 || team > 2 || chance <= 0 || !team_round_going || lights_camera_action > 0) {
		op_bot[me].push_from = 0;
		return false;
	}
	int mine = team_alive(team), theirs = team_alive(3 - team);
	// the foes it knows of, and the team's middle
	vec3_t known[KM_MAX];
	int nk = 0;
	for (int c = 1; c <= game.maxclients && c <= KM_MAX; c++)
		if (km_enemy(self, g_edicts + c) && km_where(self, c, known[nk], NULL, NULL))
			nk++;
	vec3_t mid = { 0, 0, 0 };
	int nm = 0;
	for (int c = 1; c <= game.maxclients; c++) {
		edict_t *e = g_edicts + c;
		if (e->inuse && e->client && e->client->resp.team == team && e->solid != SOLID_NOT && e->health > 0) {
			VectorAdd(mid, e->s.origin, mid);
			nm++;
		}
	}
	if (nm)
		VectorScale(mid, 1.0f / nm, mid);
	int why = 0, best = -1;
	float bd = 1e9f;
	for (int k = 0; k < nk; k++) {
		float d = Distance(known[k], mid);
		if (d < bd) {
			bd = d;
			best = k;
		}
	}
	if (best >= 0 && mine >= 2 && mine > theirs)
		why = 1;
	else {
		// locally: any known foe with fewer of his own near him than ours
		for (int k = 0; k < nk && !why; k++) {
			int ours = 0, his = 0;
			for (int c = 1; c <= game.maxclients; c++) {
				edict_t *e = g_edicts + c;
				if (e->inuse && e->client && e->client->resp.team == team && e->solid != SOLID_NOT && e->health > 0 &&
					Distance(e->s.origin, known[k]) < PUSH_NEAR_MINE)
					ours++;
			}
			for (int j = 0; j < nk; j++)
				if (Distance(known[j], known[k]) < PUSH_NEAR_THEIRS)
					his++;
			if (ours >= 2 && ours > his && Distance(self->s.origin, known[k]) < PUSH_NEAR_MINE) {
				why = 2;
				best = k;
			}
		}
	}
	if (!why) {
		op_bot[me].push_from = 0;
		return false;
	}
	if (!was) {
		float p = chance;
		if (op_wclass(self) == 1)
			p *= 0.5f;      // the rifle stays back half the time
		if (random() >= p) {
			op_bot[me].push_checked = level.framenum + 2 * HZ;  // not this time: weighed again in 2.5 s
			return false;
		}
		op_bot[me].push_from = level.framenum;
		if (getenv("DN_OP"))    // PUSH temporary
			gi.dprintf("PUSH %d c%d why %d mine %d theirs %d known %d\n", (int)level.framenum, me, why, mine, theirs, nk);
	}
	op_bot[me].push_why = why;
	VectorCopy(known[best], op_bot[me].push_at);
	return true;
}

/*
 * Perches: where the players with the sniper rifle stood still high up
 * (the upper third of the heights the players were at), from their
 * recorded movement. A sniper, or a holder in its role's time, low and
 * without one in sight, walks the nav graph to one (weighted by how long
 * they stood there and how near it is) - the pieces of the players'
 * movement near the bot hardly ever go up once it is down (the bots'
 * snipers were upstairs 20-35% of the time, the players' 48%).
 */
#define PERCH_MAX   32
static struct {
	int     n, built_for;
	vec3_t  o[PERCH_MAX];
	float   w[PERCH_MAX];
	int     node[PERCH_MAX];
	float   zhigh;
} perch = { 0, -1 };

static int perch_cmp(const void *a, const void *b)
{
	float x = *(const float *)a, y = *(const float *)b;
	return x < y ? -1 : x > y;
}

static void perch_build(void)
{
	if (perch.built_for == op.count)
		return;
	perch.built_for = op.count;
	perch.n = 0;
	// the upper third of the heights
	static float zs[65536];
	int nz = 0;
	for (int i = 0; i < op.count; i++)
		for (int k = 0; k < op.runs[i].n; k += 5)
			if (nz < 65536)
				zs[nz++] = op.runs[i].f[k].o[2];
	if (nz < 100)
		return;
	qsort(zs, nz, sizeof(float), perch_cmp);
	perch.zhigh = zs[nz * 2 / 3];
	// sniper frames standing still up there, by cells of 128 x 128 x 64
	#define PC 4096
	static int key[PC], cnt[PC];
	static vec3_t sum[PC];
	memset(key, 0, sizeof(key));
	memset(cnt, 0, sizeof(cnt));
	memset(sum, 0, sizeof(sum));
	for (int i = 0; i < op.count; i++) {
		const op_run_t *r = &op.runs[i];
		if (r->wc != 1)
			continue;
		for (int k = 1; k < r->n; k++) {
			vec3_t a, b;
			op_origin(&r->f[k - 1], a);
			op_origin(&r->f[k], b);
			if (b[2] < perch.zhigh || !(r->f[k].flags & OPF_GROUND))
				continue;
			float dx = b[0] - a[0], dy = b[1] - a[1];
			if (dx * dx + dy * dy > 4 * 4)      // under 40 u/s
				continue;
			int kk = (((int)floorf(b[0] / 128) & 1023) << 20) | (((int)floorf(b[1] / 128) & 1023) << 10) | ((int)floorf(b[2] / 64) & 1023);
			unsigned h = ((unsigned)kk * 2654435761u) & (PC - 1);
			while (cnt[h] && key[h] != kk)
				h = (h + 1) & (PC - 1);
			key[h] = kk;
			cnt[h]++;
			VectorAdd(sum[h], b, sum[h]);
		}
	}
	// the busiest, on the graph
	for (;;) {
		int best = -1;
		for (int h = 0; h < PC; h++)
			if (cnt[h] > 20 && (best < 0 || cnt[h] > cnt[best]))
				best = h;
		if (best < 0 || perch.n >= PERCH_MAX)
			break;
		vec3_t o;
		VectorScale(sum[best], 1.0f / cnt[best], o);
		int node = tv_nearest_node(o, 128);
		if (node != INVALID) {
			VectorCopy(o, perch.o[perch.n]);
			perch.w[perch.n] = cnt[best];
			perch.node[perch.n++] = node;
		}
		cnt[best] = 0;
	}
	#undef PC
	gi.dprintf("perches: %d (high from z %.0f), busiest %.0f frames\n", perch.n, perch.zhigh, perch.n ? perch.w[0] : 0);
}

// walking to a perch (true: leave it the bot library's path)
static qboolean perch_go(edict_t *self, int me, qboolean sniper, int role, qboolean push)
{
	if (gi.cvar("bot_perch", "1", 0)->value <= 0 || push || (!sniper && role != OPR_HOLD)) {
		op_bot[me].perch_until = 0;
		return false;
	}
	perch_build();
	if (!perch.n)
		return false;
	if (op_bot[me].perch_until > level.framenum) {
		const float *o = perch.o[op_bot[me].perch];
		if (fabsf(o[0] - self->s.origin[0]) < 96 && fabsf(o[1] - self->s.origin[1]) < 96 && self->s.origin[2] > o[2] - 32) {
			op_bot[me].perch_until = 0;     // there: the pieces from here on
			op_bot[me].perch_rest = level.framenum + 20 * HZ;
			if (getenv("DN_OP"))    // PERCH temporary
				gi.dprintf("PERCHED %d c%d %d\n", (int)level.framenum, me, op_bot[me].perch);
			return false;
		}
		if (self->bot.state == BOT_MOVE_STATE_MOVE && self->bot.goal_node == perch.node[op_bot[me].perch])
			return true;
		// a fight, a plan or a piece's end reset the path: the way there again
		if (BOTLIB_CanGotoNode(self, perch.node[op_bot[me].perch], false)) {
			self->bot.goal_node = perch.node[op_bot[me].perch];
			self->bot.state = BOT_MOVE_STATE_MOVE;
			return true;
		}
		if (getenv("DN_OP"))    // PERCH temporary
			gi.dprintf("PERCHLOST %d c%d dist %.0f\n", (int)level.framenum, me, Distance(self->s.origin, o));
		op_bot[me].perch_until = 0;
		op_bot[me].perch_rest = level.framenum + 5 * HZ;
		return false;
	}
	if (level.framenum < op_bot[me].perch_rest || self->s.origin[2] >= perch.zhigh)
		return false;
	// teammates' perches are taken
	int team = self->client->resp.team;
	float sum = 0, w[PERCH_MAX];
	for (int p = 0; p < perch.n; p++) {
		w[p] = perch.w[p] / (1 + Distance(perch.o[p], self->s.origin) / 600);
		for (int c = 1; c <= game.maxclients && c <= MAX_CLIENTS; c++) {
			edict_t *t = g_edicts + c;
			if (c != me && t->inuse && t->client && t->client->resp.team == team && op_bot[c].perch_until > level.framenum && op_bot[c].perch == p)
				w[p] = 0;
		}
		sum += w[p];
	}
	if (sum <= 0)
		return false;
	float x = random() * sum;
	int pick = perch.n - 1;
	for (int p = 0; p < perch.n; p++)
		if ((x -= w[p]) <= 0) {
			pick = p;
			break;
		}
	if (!BOTLIB_CanGotoNode(self, perch.node[pick], false)) {
		op_bot[me].perch_rest = level.framenum + 5 * HZ;
		return false;
	}
	self->bot.goal_node = perch.node[pick];
	self->bot.state = BOT_MOVE_STATE_MOVE;
	op_bot[me].perch = pick;
	op_bot[me].perch_until = level.framenum + 25 * HZ;
	if (getenv("DN_OP"))    // PERCH temporary
		gi.dprintf("PERCH %d c%d to %d (%.0f %.0f %.0f) from z %.0f\n", (int)level.framenum, me, pick, perch.o[pick][0], perch.o[pick][1], perch.o[pick][2], self->s.origin[2]);
	return true;
}

// Up the players' climbs as they went up them: a bot passing the takeoff
// of a jump at least bot_ledge_count (30) players made takes it, with the
// chance bot_ledge (0.5), by a path to its landing. Bots walked past the
// (1684,116) double jump to the ledge twice as often as players and stood
// on the ledge half as often: none of the pieces they chose there climbed
// (11 Dec 2026)
/*
 * ...by a piece of the players' that makes the climb, where one starts
 * near ("bot_ledgepiece", 1): his run-up, his jump, his landing, played
 * with the keys as any piece. The climbs went by the bot library's path
 * to the takeoff and a planned jump from it - 16% of the bots' time alive
 * (4.2% on the path at a median 130 u/s, 12.1% in the jump's run-ups at
 * 204, a quarter of it stood), most of what they do mid-round that is not
 * the players' movement. The path and the plan stay for where no piece
 * goes up, and for a piece lost on the way (the 8 s still run).
 */
static int ledge_pick[MAX_CLIENTS + 1];

static int ledge_piece(edict_t *self, const vec3_t land)
{
	int best = -1;
	float bd = 1e9f;
	if (gi.cvar("bot_ledgepiece", "1", 0)->value <= 0 || !self->groundentity)
		return -1;
	for (int dx = -2; dx <= 2; dx++)
		for (int dy = -2; dy <= 2; dy++)
			for (int dz = -1; dz <= 1; dz++) {
				int h = fl_slot(fl_key(self->s.origin[0] + dx * FL_CELL, self->s.origin[1] + dy * FL_CELL, self->s.origin[2] + dz * FL_CELL), false);
				for (int i = h >= 0 ? op.cell_head[h] : -1; i >= 0; i = op.next[i]) {
					const op_run_t *r = &op.runs[i];
					if (r->climb_t < 0 || !(r->f[0].flags & OPF_GROUND) || !op_allowed(self, i))
						continue;
					float ax = fabsf(r->f[0].o[0] - self->s.origin[0]), ay = fabsf(r->f[0].o[1] - self->s.origin[1]), az = fabsf(r->f[0].o[2] - self->s.origin[2]);
					if (ax > FL_NEAR_XY || ay > FL_NEAR_XY || az > FL_NEAR_Z)
						continue;
					int j = r->climb_t + 1;
					while (j < r->n && !(r->f[j].flags & OPF_GROUND))
						j++;
					if (j >= r->n || fabsf(r->f[j].o[0] - land[0]) > 96 || fabsf(r->f[j].o[1] - land[1]) > 96 || fabsf(r->f[j].o[2] - land[2]) > 32)
						continue;
					vec3_t a0;
					op_origin(&r->f[0], a0);
					float d = Distance(a0, self->s.origin) + 64 * random();
					if (gi.cvar("bot_climbcare", "7", 0)->value > 0) {
						// his run-up is the bot's to make: none he began faster
						// than the bot can be there (it came to his takeoff at
						// 167 u/s to his 357), and rather a long one
						float ps = sqrtf((r->f[1].o[0] - r->f[0].o[0]) * (r->f[1].o[0] - r->f[0].o[0]) + (r->f[1].o[1] - r->f[0].o[1]) * (r->f[1].o[1] - r->f[0].o[1])) * 10;
						float bs = sqrtf(self->velocity[0] * self->velocity[0] + self->velocity[1] * self->velocity[1]);
						if (ps > bs + 150 || (ps > 100 && bs > 100 &&
							(r->f[1].o[0] - r->f[0].o[0]) * self->velocity[0] + (r->f[1].o[1] - r->f[0].o[1]) * self->velocity[1] < 0))
							continue;
						if (r->climb_t < 6)
							d += 96;
					}
					if (d >= bd)
						continue;
					if ((ax > FL_START_XY / 2 || ay > FL_START_XY / 2) && !fl_walkable(self, a0))
						continue;
					bd = d;
					best = i;
				}
			}
	return best;
}

static qboolean ledge_go(edict_t *self, int me, qboolean push)
{
	ledge_pick[me] = -1;
	float chance = gi.cvar("bot_ledge", "0.5", 0)->value;
	if (chance <= 0 || push) {
		op_bot[me].ledge_until = 0;
		return false;
	}
	if (op_bot[me].ledge_until > level.framenum) {
		const float *o = op_bot[me].ledge_at;
		if (self->groundentity && fabsf(o[0] - self->s.origin[0]) < 96 && fabsf(o[1] - self->s.origin[1]) < 96 && self->s.origin[2] > o[2] - 24) {
			op_bot[me].ledge_until = 0;     // up: the pieces from here on
			if (getenv("DN_OP"))    // LEDGE temporary
				gi.dprintf("LEDGEUP %d c%d\n", (int)level.framenum, me);
			return false;
		}
		// on the way to it: a piece that goes up from here, should one start near now
		if ((level.framenum + me) % 3 == 0 && (ledge_pick[me] = ledge_piece(self, o)) >= 0)
			return false;
		if (self->bot.state == BOT_MOVE_STATE_MOVE && self->bot.goal_node == op_bot[me].ledge)
			return true;
		if (BOTLIB_CanGotoNode(self, op_bot[me].ledge, false)) {
			self->bot.goal_node = op_bot[me].ledge;
			self->bot.state = BOT_MOVE_STATE_MOVE;
			return true;
		}
		op_bot[me].ledge_until = 0;
		return false;
	}
	if (level.framenum < op_bot[me].ledge_rest || !self->groundentity)
		return false;
	// the skilled seek the hard ones: from skill 5 to 10 the chance to 0.9,
	// the look out to 500, the next look after 8 s not 20, jumps 10 players
	// made, not 30, and the hardest in reach, not the most used
	float sk = Q_clipf((BOTLIB_SkillLevel(self) - 5) / 5, 0, 1) * gi.cvar("bot_ledge_skill", "1", 0)->value;
	chance = min(chance + (0.9f - chance) * sk, 1.0f);
	int mincount = (int)gi.cvar("bot_ledge_count", "30", 0)->value;
	mincount = (int)(mincount - (mincount - 10) * sk);
	vec3_t land;
	int node = BOTLIB_MoveClimbNear(self->s.origin, 300 + 200 * sk, mincount, land, sk, BOTLIB_PathSkillCap(self));
	if (node < 0)
		return false;
	op_bot[me].ledge_rest = level.framenum + (int)((20 - 12 * sk) * HZ);   // one look per pass
	if (random() >= chance || !BOTLIB_CanGotoNode(self, node, false))
		return false;
	op_bot[me].ledge = node;
	VectorCopy(land, op_bot[me].ledge_at);
	op_bot[me].ledge_until = level.framenum + 8 * HZ;
	if ((ledge_pick[me] = ledge_piece(self, land)) >= 0) {
		if (getenv("DN_OP"))    // LEDGE temporary
			gi.dprintf("LEDGE %d c%d to %.0f %.0f %.0f from %.0f %.0f %.0f piece %d\n", (int)level.framenum, me, land[0], land[1], land[2], self->s.origin[0], self->s.origin[1], self->s.origin[2], ledge_pick[me]);
		return false;
	}
	self->bot.goal_node = node;
	self->bot.state = BOT_MOVE_STATE_MOVE;
	if (getenv("DN_OP"))    // LEDGE temporary
		gi.dprintf("LEDGE %d c%d to %.0f %.0f %.0f from %.0f %.0f %.0f\n", (int)level.framenum, me, land[0], land[1], land[2], self->s.origin[0], self->s.origin[1], self->s.origin[2]);
	return true;
}

/*
 * On a roof, as the players were on gangsta's (3571 minutes of them, 11
 * Dec 2026; the roofs with a middle - a node 96 or more from a drop): up
 * there 31% of their time (the bots 19%), standing 16% of it, and of
 * that in the middle 45% (the bots 31-34%, 21-27% with a teammate's
 * fight near). Their holds are short - 1.4 s at the median, 90% under
 * 3 s - and they came to the edge 8 times a minute, quiet or with shots
 * heard or a teammate fighting near alike (8.4, 8.7, 8.0).
 * A bot on a roof (read from the map: the sky straight over it and a drop
 * of 96 or more within 256 - roof_node) that is not rushing or pushing:
 *   - with nobody known about lately (seen, heard or called out within
 *     bot_roof_know, 3 s, and within bot_roof_range, 1200): to the roof's
 *     middle - the node at its height within 500 furthest from a drop -
 *     and holds there 1-3 s (bot_roof_hold 1 scales it), then its way
 *     on, and again 2-6 s later;
 *   - with a man known about: a peek with the chance bot_roofpeek (0.5)
 *     when a teammate within 800 of it fights him, bot_roofpeek_sound
 *     (0.5) when he is only heard or called out - a look once a second -
 *     to the nearest node on the roof with him in sight from it, held
 *     2-3 s, and back to the middle if he did not show;
 *   - its next piece, with the chance bot_roofstay (0.5), one that ends
 *     on a roof.
 */
enum { ROOF_NONE, ROOF_MID, ROOF_HOLD, ROOF_PEEK, ROOF_PEEKHOLD };
static float *roof_clear;       // per node: how far to a drop (-1 not yet)
static signed char *roof_flag;  // per node: a roof (from the map: sky above, a drop near), -1 not yet
static int roof_clear_n;

static float roof_clearance(int n)
{
	if (roof_clear_n != numnodes) {
		free(roof_clear);
		roof_clear = malloc(sizeof(float) * (numnodes ? numnodes : 1));
		free(roof_flag);
		roof_flag = malloc(numnodes ? numnodes : 1);
		for (int i = 0; i < numnodes; i++) {
			roof_clear[i] = -1;
			roof_flag[i] = -1;
		}
		roof_clear_n = numnodes;
	}
	if (n < 0 || n >= numnodes)
		return 0;
	if (roof_clear[n] >= 0)
		return roof_clear[n];
	float best = 256;
	vec3_t o = { nodes[n].origin[0], nodes[n].origin[1], nodes[n].origin[2] + 8 };
	for (int a = 0; a < 8; a++) {
		vec3_t dir = { cosf(a * M_PI / 4), sinf(a * M_PI / 4), 0 }, p, q, prev;
		VectorCopy(o, prev);
		for (float d = 16; d < best; d += 16) {
			VectorMA(o, d, dir, p);
			if (gi.trace(prev, NULL, NULL, p, NULL, MASK_PLAYERSOLID).fraction < 1)
				break;      // a wall: no drop this way
			VectorCopy(p, q);
			q[2] -= 72;
			if (gi.trace(p, NULL, NULL, q, NULL, MASK_PLAYERSOLID).fraction == 1) {
				best = d;   // nothing under: the edge
				break;
			}
			VectorCopy(p, prev);
		}
	}
	roof_clear[n] = best;
	return best;
}

// Read from the map's own brushes: a node is on a roof with the sky
// straight over it (not an upper floor indoors) and a drop of 96 or more
// within 256 of it (not the open ground)
static qboolean roof_node(int n)
{
	roof_clearance(n);      // (sizes the tables)
	if (n < 0 || n >= numnodes)
		return false;
	if (roof_flag[n] >= 0)
		return roof_flag[n];
	roof_flag[n] = 0;
	vec3_t o = { nodes[n].origin[0], nodes[n].origin[1], nodes[n].origin[2] + 8 }, up;
	VectorCopy(o, up);
	up[2] += 8192;
	trace_t tr = gi.trace(o, NULL, NULL, up, NULL, MASK_SOLID);
	if (tr.fraction == 1 || !tr.surface || !(tr.surface->flags & SURF_SKY))
		return false;
	for (int a = 0; a < 8; a++) {
		vec3_t dir = { cosf(a * M_PI / 4), sinf(a * M_PI / 4), 0 }, p, q, prev;
		VectorCopy(o, prev);
		for (float d = 16; d <= 256; d += 16) {
			VectorMA(o, d, dir, p);
			if (gi.trace(prev, NULL, NULL, p, NULL, MASK_PLAYERSOLID).fraction < 1)
				break;
			VectorCopy(p, q);
			q[2] -= 96;
			if (gi.trace(p, NULL, NULL, q, NULL, MASK_PLAYERSOLID).fraction == 1) {
				roof_flag[n] = 1;
				return true;
			}
			VectorCopy(p, prev);
		}
	}
	return false;
}

static qboolean roof_on(edict_t *self)
{
	if (!self->groundentity || numnodes <= 0)
		return false;
	int n = tv_nearest_node(self->s.origin, 96);
	return n != INVALID && roof_node(n) && fabsf(nodes[n].origin[2] - self->s.origin[2]) < 40;
}

// the freshest known man within range, and whether a teammate near fights him
static qboolean roof_threat(edict_t *self, vec3_t at, qboolean *mate_fights)
{
	int me = self - g_edicts, best_age = (int)(gi.cvar("bot_roof_know", "3", 0)->value * HZ) + 1, him = 0;
	float range = gi.cvar("bot_roof_range", "1200", 0)->value;
	for (int c = 1; c <= game.maxclients && c <= KM_MAX; c++) {
		edict_t *e = g_edicts + c;
		vec3_t o;
		int age;
		if (km_enemy(self, e) && km_where(self, c, o, &age, NULL) && age < best_age && Distance(o, self->s.origin) < range &&
			!BOTLIB_SniperFar(self, e)) {       // (no peek at a sniper far off)
			best_age = age;
			VectorCopy(o, at);
			him = c;
		}
	}
	*mate_fights = false;
	if (!him)
		return false;
	for (int c = 1; c <= game.maxclients && c <= MAX_CLIENTS; c++) {
		edict_t *t = g_edicts + c;
		if (c == me || !t->inuse || !t->client || !IS_ALIVE(t) || !OnSameTeam(self, t) || Distance(t->s.origin, self->s.origin) > 800)
			continue;
		// a bot in sight of him, or anyone who has hurt him or been hurt lately
		if ((t->is_bot && t->bot.see_enemies && t->enemy == g_edicts + him) ||
			(km[c][him].at && level.framenum - km[c][him].at < HZ && km[c][him].how == KM_SEEN))
			*mate_fights = true;
	}
	return true;
}

static int roof_pick_mid(edict_t *self)
{
	int best = -1;
	float bs = -1e9f;
	for (int n = 0; n < numnodes; n++) {
		if (fabsf(nodes[n].origin[2] - self->s.origin[2]) > 32 || Distance(nodes[n].origin, self->s.origin) > 500 || !roof_node(n))
			continue;
		float d = Distance(nodes[n].origin, self->s.origin);
		if (d > 500)
			continue;
		float s = roof_clearance(n) - d * 0.15f;
		if (s > bs) {
			bs = s;
			best = n;
		}
	}
	return best;
}

static int roof_pick_peek(edict_t *self, const vec3_t at)
{
	vec3_t p = { at[0], at[1], at[2] + 16 };
	int best = -1;
	float bd = 1e9f;
	for (int n = 0; n < numnodes; n++) {
		if (fabsf(nodes[n].origin[2] - self->s.origin[2]) > 32)
			continue;
		float d = Distance(nodes[n].origin, self->s.origin);
		if (d > 600 || d >= bd || !roof_node(n))
			continue;
		vec3_t eye = { nodes[n].origin[0], nodes[n].origin[1], nodes[n].origin[2] + 22 };
		if (gi.trace(eye, NULL, NULL, p, NULL, MASK_SOLID).fraction < 1)
			continue;
		bd = d;
		best = n;
	}
	return best;
}

static qboolean roof_path(edict_t *self, int me, int node)
{
	if (self->bot.state == BOT_MOVE_STATE_MOVE && self->bot.goal_node == node)
		return true;
	if (!BOTLIB_CanGotoNode(self, node, false))
		return false;
	self->bot.goal_node = node;
	self->bot.state = BOT_MOVE_STATE_MOVE;
	return true;
}

static void roof_set(edict_t *self, int me, int mode, int node, float secs, const char *why)
{
	op_bot[me].roof = mode;
	op_bot[me].roof_node = node;
	op_bot[me].roof_until = level.framenum + (int)(secs * HZ);
	if (node >= 0)
		VectorCopy(nodes[node].origin, op_bot[me].roof_at);
	if (getenv("DN_OP"))    // ROOF temporary
		gi.dprintf("ROOF %d c%d %s node %d at %.0f %.0f %.0f from %.0f %.0f %.0f clear %.0f\n", (int)level.framenum, me, why, node,
			node >= 0 ? nodes[node].origin[0] : 0, node >= 0 ? nodes[node].origin[1] : 0, node >= 0 ? nodes[node].origin[2] : 0,
			self->s.origin[0], self->s.origin[1], self->s.origin[2], node >= 0 ? roof_clearance(node) : 0);
}

static qboolean roof_go(edict_t *self, int me, int role, qboolean push)
{
	if (gi.cvar("bot_roof", "1", 0)->value <= 0 || push || role == OPR_RUSH || !roof_on(self)) {
		op_bot[me].roof = ROOF_NONE;
		return false;
	}
	int mode = op_bot[me].roof;
	if (mode != ROOF_NONE && level.framenum > op_bot[me].roof_until) {
		if (mode == ROOF_PEEKHOLD || mode == ROOF_PEEK) {
			int mid = roof_pick_mid(self);      // he did not show: back from the edge
			if (mid >= 0 && roof_path(self, me, mid)) {
				roof_set(self, me, ROOF_MID, mid, 8, "back");
				return true;
			}
		}
		op_bot[me].roof = ROOF_NONE;
		op_bot[me].roof_rest = level.framenum + (int)((2 + 4 * random()) * HZ);
		return false;
	}
	vec3_t at = { 0 };
	qboolean fights;
	qboolean known = roof_threat(self, at, &fights);
	// a man known: a look for a peek, once a second
	if (known && mode != ROOF_PEEK && mode != ROOF_PEEKHOLD && level.framenum >= op_bot[me].roof_look) {
		op_bot[me].roof_look = level.framenum + HZ;
		float p = fights ? gi.cvar("bot_roofpeek", "0.5", 0)->value : gi.cvar("bot_roofpeek_sound", "0.5", 0)->value;
		if (random() < p) {
			int n = roof_pick_peek(self, at);
			if (n >= 0 && roof_path(self, me, n)) {
				roof_set(self, me, ROOF_PEEK, n, 5, fights ? "peek-fight" : "peek");
				return true;
			}
		}
	}
	switch (mode) {
	case ROOF_PEEK:
		if (Distance(self->s.origin, op_bot[me].roof_at) < 40) {
			roof_set(self, me, ROOF_PEEKHOLD, op_bot[me].roof_node, 2 + random(), "peeking");
			return true;
		}
		return roof_path(self, me, op_bot[me].roof_node);
	case ROOF_PEEKHOLD:
	case ROOF_HOLD:
		return true;                // (a man known: the look for a peek above, each second)
	case ROOF_MID:
		if (Distance(self->s.origin, op_bot[me].roof_at) < 40) {
			roof_set(self, me, ROOF_HOLD, op_bot[me].roof_node, (1 + 2 * random()) * gi.cvar("bot_roof_hold", "1", 0)->value, "hold");
			return true;
		}
		return roof_path(self, me, op_bot[me].roof_node) || (op_bot[me].roof = ROOF_NONE, false);
	}
	// up on a roof, nothing on: to its middle
	if (known || level.framenum < op_bot[me].roof_rest)
		return false;
	int mid = roof_pick_mid(self);
	if (mid < 0)
		return false;
	if (Distance(nodes[mid].origin, self->s.origin) < 40) {
		roof_set(self, me, ROOF_HOLD, mid, (1 + 2 * random()) * gi.cvar("bot_roof_hold", "1", 0)->value, "hold");
		return true;
	}
	if (!roof_path(self, me, mid))
		return false;
	roof_set(self, me, ROOF_MID, mid, 8, "mid");
	return true;
}

// on a roof: with nobody known about, none of the pieces that end at a
// roof's edge - players go to the edge to shoot (a shot within 2 s of 58%
// of their trips there, the bots' 28%), and the bots walked to it for
// nothing; then, with the chance bot_roofstay, the pieces that end on one
static int op_by_roof(edict_t *self, int *list, float *dist, int n)
{
	if (n < 2 || !roof_on(self))
		return n;
	vec3_t at;
	qboolean fights;
	if (gi.cvar("bot_roofedge", "1", 0)->value > 0 && !roof_threat(self, at, &fights)) {
		int m = 0;
		for (int c = 0; c < n; c++) {
			const op_run_t *r = &op.runs[list[c]];
			vec3_t end;
			op_origin(&r->f[r->n - 1], end);
			int node = tv_nearest_node(end, 96);
			if (node != INVALID && roof_node(node) && fabsf(nodes[node].origin[2] - end[2]) < 40 && roof_clearance(node) <= 48)
				continue;
			if (dist)
				dist[m] = dist[c];
			list[m++] = list[c];
		}
		if (m)
			n = m;
	}
	if (n < 2 || random() >= gi.cvar("bot_roofstay", "0.5", 0)->value)
		return n;
	int m = 0;
	for (int c = 0; c < n; c++) {
		const op_run_t *r = &op.runs[list[c]];
		vec3_t end;
		op_origin(&r->f[r->n - 1], end);
		int node = tv_nearest_node(end, 96);
		if (node != INVALID && roof_node(node) && fabsf(nodes[node].origin[2] - end[2]) < 40) {
			if (dist)
				dist[m] = dist[c];
			list[m++] = list[c];
		}
	}
	return m ? m : n;
}

// holding on the roof (the middle, or a peek): no keys, the view free
qboolean BOTLIB_RoofHold(edict_t *self)
{
	int me = self - g_edicts;
	if (me < 1 || me > MAX_CLIENTS || self->bot.see_enemies)
		return false;
	int m = op_bot[me].roof;
	return (m == ROOF_HOLD || m == ROOF_PEEKHOLD) && level.framenum <= op_bot[me].roof_until && roof_on(self);
}

static void roof_dump(void)     // ROOF temporary: the roof nodes, for the analysis
{
	static int dumped;
	if (dumped || !getenv("DN_ROOFDUMP") || numnodes <= 0)
		return;
	dumped = 1;
	int sky = 0, hit = 0, roofs = 0;
	for (int n = 0; n < numnodes; n++) {
		vec3_t o = { nodes[n].origin[0], nodes[n].origin[1], nodes[n].origin[2] + 8 }, up = { o[0], o[1], o[2] + 8192 };
		trace_t tr = gi.trace(o, NULL, NULL, up, NULL, MASK_SOLID);
		hit += tr.fraction < 1;
		sky += tr.fraction < 1 && tr.surface && (tr.surface->flags & SURF_SKY);
		if (n < 3)
			gi.dprintf("ROOFDBG node %d frac %.3f surf %s flags %x\n", n, tr.fraction, tr.surface ? tr.surface->name : "-", tr.surface ? tr.surface->flags : 0);
		if (roof_node(n)) {
			roofs++;
			gi.dprintf("ROOFNODE %d %.0f %.0f %.0f %.0f\n", n, nodes[n].origin[0], nodes[n].origin[1], nodes[n].origin[2], roof_clearance(n));
		}
	}
	gi.dprintf("ROOFDBG nodes %d hit %d sky %d roofs %d\n", numnodes, hit, sky, roofs);
}

#define PL_CLOSE        550
static qboolean pl_sees(const vec3_t from, const vec3_t to);
static qboolean fl_choose(edict_t *self, int me)
{
	roof_dump();
	static cvar_t *bot_flows;
	if (!bot_flows)
		bot_flows = gi.cvar("bot_flows", "1", 0);
	if (bot_flows->value <= 0 || !op.cell_key || op.count <= op.nopen)
		return false;
	if (!team_round_going || lights_camera_action > 0 || self->bot.see_enemies ||
		BOTLIB_MoveBusy(self) || op_bot[me].retry_at > level.framenum) {
		fl_why[me] = !team_round_going || lights_camera_action > 0 ? 3 : self->bot.see_enemies ? 4 : BOTLIB_MoveBusy(self) ? 5 : fl_wait[me];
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
	// the enemy's spawn tells where he comes from early in the round; by
	// the end of it he is anywhere
	float sp = gi.cvar("bot_sidepaths", "1", 0)->value * max(0.25f, 1 - current_round_length / (gi.cvar("bot_spawnlook_fade", "45", 0)->value * HZ));
	int fl_pre[2] = { nc, nn };     // FLWHY temporary
	nc = op_by_side(self, cand, NULL, nc, sp);
	nn = op_by_side(self, near, near_d, nn, sp);
	nc = op_by_weapon(self, cand, NULL, nc);
	nn = op_by_weapon(self, near, near_d, nn);
	nc = op_by_skill(self, cand, NULL, nc);
	nn = op_by_skill(self, near, near_d, nn);
	nc = op_by_chain(self, me, cand, NULL, nc);
	nn = op_by_chain(self, me, near, near_d, nn);
	nc = op_by_roof(self, cand, NULL, nc);
	nn = op_by_roof(self, near, near_d, nn);
	int pick = -1;
	qboolean walk = false;
	static cvar_t *bot_hunt;
	if (!bot_hunt)
		bot_hunt = gi.cvar("bot_hunt", "0.7", 0);
	// late in the round the players go looking: certain from 20 s on
	float hunt = bot_hunt->value;
	qboolean late = current_round_length > gi.cvar("bot_huntlate", "8", 0)->value * HZ;
	// a sniper holds high ground and lets them come: players with the rifle
	// are upstairs 48% of their time, the bots with it were 12% (they hunted
	// like the rest, certain from 8 s on). Not looking for good until a
	// minute in, and a quarter of the time before ("bot_sniperhigh")
	static cvar_t *sniperhigh;
	if (!sniperhigh)
		sniperhigh = gi.cvar("bot_sniperhigh", "1", 0);
	qboolean sniper = sniperhigh->value > 0 && op_wclass(self) == 1;
	int role = op_role(self);
	if (sniper || role == OPR_SNIPE) {
		// the rifle holds back the whole round, roles or not (once the
		// roles ran out at 12 s the snipers hunted like the rest)
		late = current_round_length > 60 * HZ;
		if (!late)
			hunt = min(hunt, 0.25f);
	} else if (role == OPR_HOLD) {
		late = false;
		hunt = 0;
	} else if (role == OPR_RUSH)
		late = true;    // at them from the start
	qboolean push = op_push(self, me);
	if (push || glimpse_closein(self, me)) {
		late = true;
		hunt = 1;
	}
	if ((fl_why[me] = 9, roof_go(self, me, role, push)) || (fl_why[me] = 13, ledge_go(self, me, push)) || (fl_why[me] = 14, perch_go(self, me, sniper, role, push))) {
		fl_goal[me] = fl_why[me];
		return false;
	}
	fl_why[me] = 0;
	if (ledge_pick[me] >= 0) {
		// the players' own way up the climb it chose (ledge_piece)
		int lp = ledge_pick[me];
		vec3_t a0;
		op_origin(&op.runs[lp].f[0], a0);
		ledge_pick[me] = -1;
		if (getenv("DN_OP"))    // LEDGE temporary
			gi.dprintf("LEDGEPIECE %d c%d run %d climb %d\n", (int)level.framenum, me, lp, op.runs[lp].climb_t);
		op_bot[me].run = lp;
		fl_goal[me] = 15;
		op_bot[me].t0 = level.framenum;
		op_bot[me].lost = op_bot[me].resync = 0;
		op_bot[me].approach = fabsf(a0[0] - self->s.origin[0]) > FL_START_XY / 2 || fabsf(a0[1] - self->s.origin[1]) > FL_START_XY / 2;
		op_bot[me].approach_until = level.framenum + 2 * HZ;
		self->bot.state = BOT_MOVE_STATE_NAV;
		self->bot.goal_node = INVALID;
		self->bot.node_list_count = 0;
		return true;
	}
	if (late && hunt > 0)
		hunt = 1;
	// where it believes the enemy is (never where he is: km_targets)
	vec3_t tg[KM_MAX];
	qboolean guess;
	int ntg = km_targets(self, tg, KM_MAX, &guess);
	if (push) {
		VectorCopy(op_bot[me].push_at, tg[0]);     // all on the same foe
		ntg = 1;
		guess = false;
	}
	if (late && !fleeing && nn > 0 && ntg && !guess) {
		// none of the pieces here gets it nearer him: one a little off that does
		float now = 1e9f, best_here = 1e9f, best_near = 1e9f;
		int bn = -1;
		for (int i = 0; i < ntg; i++)
			now = min(now, Distance(self->s.origin, tg[i]));
		for (int pass = 0; pass < 2; pass++) {
			int cnt = pass ? nn : nc, *list = pass ? near : cand;
			for (int c = 0; c < cnt; c++) {
				const op_run_t *r = &op.runs[list[c]];
				vec3_t e;
				op_origin(&r->f[r->n - 1], e);
				float d = 1e9f;
				for (int i = 0; i < ntg; i++)
					d = min(d, Distance(e, tg[i]));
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
	// the climbs taken up as the players took them: bots walked past the
	// map's busiest double jump twice as often as the players, and were
	// up on its ledge half as often - the hunt and the other filters left
	// the climbing pieces out. Of the pieces that fit, those climbing in
	// their first 3 s, with the chance bot_climbbias (off: 0.5 changed nothing at that ledge, 11 Dec 2026)
	if (pick < 0 && nc > 1 && !fleeing && random() < gi.cvar("bot_climbbias", "0", 0)->value) {
		int m = 0;
		for (int c = 0; c < nc; c++)
			if (op.runs[cand[c]].climb_t >= 0 && op.runs[cand[c]].climb_t < 30)
				m++;
		if (m) {
			m = 0;
			for (int c = 0; c < nc; c++)
				if (op.runs[cand[c]].climb_t >= 0 && op.runs[cand[c]].climb_t < 30)
					cand[m++] = cand[c];
			nc = m;
		}
	}
	if (pick < 0 && nc > 1 && !fleeing && ntg && random() < hunt) {
		// players go to the fight: of the pieces that fit, one of those
		// ending nearest an enemy (the quarter nearest)
		static float d_end[4096];
		for (int c = 0; c < nc; c++) {
			const op_run_t *r = &op.runs[cand[c]];
			vec3_t e;
			op_origin(&r->f[r->n - 1], e);
			float best = 1e9f;
			for (int i = 0; i < ntg; i++)
				best = min(best, Distance(e, tg[i]));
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
	if (role == OPR_HOLD && !push && pick < 0 && nc > 1) {
		// a holder stays on its spot: the pieces where players stayed put
		int m = 0;
		for (int c = 0; c < nc; c++) {
			const op_run_t *r = &op.runs[cand[c]];
			float dx = r->f[r->n - 1].o[0] - r->f[0].o[0], dy = r->f[r->n - 1].o[1] - r->f[0].o[1];
			if (dx * dx + dy * dy < 160 * 160)
				cand[m++] = cand[c];
		}
		nc = m ? m : nc;
	}
	// players who got up stay up: upstairs 31% of their time, the bots 15%.
	// Of the pieces that fit, those not taking it down, with the chance
	// bot_stayup (snipers always)
	if (pick < 0 && nc > 1 && !fleeing && !push) {
		float stay = gi.cvar("bot_stayup", "0.6", 0)->value;
		if (sniper)
			stay = max(stay, 1.0f);
		if (stay > 0 && random() < stay) {
			int m = 0;
			for (int c = 0; c < nc; c++) {
				const op_run_t *r = &op.runs[cand[c]];
				if (r->f[r->n - 1].o[2] >= self->s.origin[2] - 48)
					m++;
			}
			if (m) {
				m = 0;
				for (int c = 0; c < nc; c++) {
					const op_run_t *r = &op.runs[cand[c]];
					if (r->f[r->n - 1].o[2] >= self->s.origin[2] - 48)
						cand[m++] = cand[c];
				}
				nc = m;
			}
		}
	}
	if ((sniper || role == OPR_HOLD) && !push && pick < 0 && nc > 1) {
		// and of the pieces that fit, the half ending highest (holders
		// too: they take high ground over the way in)
		static float z_end[4096];
		float lo = 1e9f, hi = -1e9f;
		for (int c = 0; c < nc && c < 4096; c++) {
			const op_run_t *r = &op.runs[cand[c]];
			z_end[c] = r->f[r->n - 1].o[2];
			lo = min(lo, z_end[c]);
			hi = max(hi, z_end[c]);
		}
		if (hi - lo > 32) {
			float cut = lo + (hi - lo) * 0.5f;
			int m = 0;
			for (int c = 0; c < nc && c < 4096; c++)
				if (z_end[c] >= cut)
					cand[m++] = cand[c];
			nc = m > 0 ? m : nc;
		}
	}
	if (pick >= 0)
		;
	else if (nc > 1 && pb_on())
		pick = pb_pick(cand, nc);
	else if (nc) {
		pick = cand[rand() % nc];
		// after a sniper: one not ending in his view far off, if a few tries find it
		vec3_t so, end;
		int him = shy_of(self);
		if (him && km_where(self, him, so, NULL, NULL))
			for (int tries = 0; tries < 8; tries++) {
				op_origin(&op.runs[pick].f[op.runs[pick].n - 1], end);
				if (Distance(end, so) < PL_CLOSE || !pl_sees(end, so))
					break;
				pick = cand[rand() % nc];
			}
	} else if (nn) {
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
		fl_wait[me] = fl_why[me] = fl_pre[0] + fl_pre[1] == 0 ? 10 : nc + nn == 0 ? 11 : 12;
		if (getenv("DN_OP"))    // FLWHY temporary
			gi.dprintf("FLNONE %d c%d at %.0f %.0f %.0f pre %d %d post %d %d gnd %d speed %.0f\n", (int)level.framenum, me, self->s.origin[0], self->s.origin[1], self->s.origin[2], fl_pre[0], fl_pre[1], nc, nn, self->groundentity != NULL, speed);
		return false;
	}
	op_bot[me].run = pick;
	fl_goal[me] = 0;
	if (getenv("DN_OP"))    // DIFF temporary
		gi.dprintf("DIFF %d c%d %.2f dj %d fast %d skill %.1f wc %d/%d\n", (int)level.framenum, me, op.runs[pick].diff, op.runs[pick].dj, op.runs[pick].fast, self->bot.skill.overall, op.runs[pick].wc, op_wclass(self));
	op_bot[me].t0 = level.framenum;
	op_bot[me].lost = op_bot[me].resync = 0;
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
static int *pl_seen;     // the piece's end seen from him: 1/2 for no/yes, this plan (by pl_stamp2)
static int *pl_stamp2;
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

static qboolean pl_make(edict_t *self, edict_t *enemy, const vec3_t at, qboolean close);

qboolean BOTLIB_PlanFlank(edict_t *self, edict_t *enemy)
{
	return pl_make(self, enemy, enemy ? enemy->s.origin : vec3_origin, false);
}

// close: not a flank but a way up to him (PL_CLOSE), from any side, dear
// where he sees it, the middles of the pieces too; with none all the way,
// the nearest place out of his sight that gains 300 on him
static qboolean pl_make(edict_t *self, edict_t *enemy, const vec3_t at, qboolean close)
{
	int me = self - g_edicts;
	if (me < 1 || me > MAX_CLIENTS || !op.cell_key || op.count <= op.nopen || !enemy)
		return false;
	// one plan a server frame: each is up to 1500 pieces expanded, and on
	// the server they were the last 130-140 ms frames (11 Dec 2026)
	static int planned_at = -1;
	if (planned_at == level.framenum)
		return false;
	planned_at = level.framenum;
	static int pl_alloc;
	if (pl_alloc < op.count) {
		free(pl_cost);
		free(pl_parent);
		free(pl_depth);
		free(pl_stamp);
		free(pl_seen);
		free(pl_stamp2);
		pl_cost = NULL;
		pl_alloc = op.count;
	}
	if (!pl_cost) {
		pl_cost = malloc(sizeof(float) * op.count);
		pl_parent = malloc(sizeof(int) * op.count);
		pl_depth = malloc(sizeof(int) * op.count);
		pl_stamp = calloc(op.count, sizeof(int));
		pl_seen = malloc(sizeof(int) * op.count);
		pl_stamp2 = calloc(op.count, sizeof(int));
		if (!pl_cost || !pl_parent || !pl_depth || !pl_stamp || !pl_seen || !pl_stamp2)
			return false;
	}
	pl_round++;

	vec3_t e, side;
	VectorCopy(at, e);
	VectorSubtract(self->s.origin, e, side);
	float part_d = VectorLength(side) - 300;
	int part = -1;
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
					float c0 = 1;
					if (close) {
						// the first one too: hidden rather than not, and one it can get to
						// (a third of the plans ended on the way to their start)
						vec3_t m;
						if ((fabsf(a0[0] - self->s.origin[0]) > FL_START_XY / 2 || fabsf(a0[1] - self->s.origin[1]) > FL_START_XY / 2) && !fl_walkable(self, a0))
							continue;
						op_origin(&op.runs[i].f[op.runs[i].n - 1], m);
						pl_seen[i] = pl_sees(m, e) ? 2 : 1;
						op_origin(&op.runs[i].f[op.runs[i].n / 3], m);
						if (pl_sees(m, e)) {
							c0 += PL_SEEN_COST;
							if (pl_seen[i] == 1)
								pl_seen[i] = 3;
						}
						if (pl_seen[i] == 2)
							c0 += 2 * PL_SEEN_COST;
						pl_stamp2[i] = pl_round;
					}
					pl_cost[i] = c0;
					pl_parent[i] = -1;
					pl_depth[i] = 1;
					pl_push(heap, &hn, c0, i);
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
		if (close) {
			if (dist <= PL_CLOSE && fabsf(dz) < 300) {
				goal = a;
				break;
			}
			if (dist < part_d && (pl_stamp2[a] == pl_round ? pl_seen[a] != 2 : !pl_sees(end, e))) {
				part_d = dist;
				part = a;
			}
		} else if (dist >= PL_NEAR && dist <= PL_FAR && fabsf(dz) < 200 && DotProduct(d, side) <= cos_flank &&
			(pl_stamp2[a] == pl_round ? pl_seen[a] == 2 : pl_sees(end, e))) {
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
					// reached as cheaply already: no trace (it was traced for
					// every neighbour of every piece, tens of thousands a plan)
					if (pl_stamp[b] == pl_round && pl_cost[b] <= it.c + 1)
						continue;
					if (pl_stamp2[b] != pl_round) {
						vec3_t bend;
						op_origin(&op.runs[b].f[op.runs[b].n - 1], bend);
						pl_seen[b] = pl_sees(bend, e) ? 2 : 1;
						if (close && pl_seen[b] == 1) {
							op_origin(&op.runs[b].f[op.runs[b].n / 2], bend);
							if (pl_sees(bend, e))
								pl_seen[b] = 3;     // (its middle only: dear, its end good to stop at)
						}
						pl_stamp2[b] = pl_round;
					}
					float c = it.c + 1 + (pl_seen[b] >= 2 ? (close ? 2 : 1) * PL_SEEN_COST : 0);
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
	if (goal < 0)
		goal = part;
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
	op_bot[me].lost = op_bot[me].resync = 0;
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
		gi.dprintf("FLANKEND %d c%d %s at piece %d of %d shy %d see %d c%d w %d dist %.0f\n", (int)level.framenum, me, why, op_bot[me].plan_i + 1, op_bot[me].plan_n, shy_of(self), self->bot.see_enemies,
			self->enemy ? (int)(self->enemy - g_edicts) : 0, self->enemy && self->enemy->client && self->enemy->client->weapon ? self->enemy->client->weapon->typeNum : 0, self->enemy ? Distance(self->s.origin, self->enemy->s.origin) : 0);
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
	if (BOTLIB_DrillOn())
		return false;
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

// the way round to the sniper it would not fight from afar: looked for
// once half a second, from where it last saw him (or heard of him)
static qboolean shy_try(edict_t *self, int me)
{
	int him = shy_of(self);
	vec3_t o;
	if (!him || self->bot.see_enemies || !self->groundentity || BOTLIB_MoveBusy(self) || level.framenum < shy[me].plan_at ||
		!km_where(self, him, o, NULL, NULL) || Distance(o, self->s.origin) < PL_CLOSE)
		return false;
	shy[me].plan_at = level.framenum + HZ / 2 + rand() % 3;
	qboolean ok = pl_make(self, g_edicts + him, o, true);
	if (getenv("DN_SEE"))   // SHY temporary
		gi.dprintf("SHYPLAN %d c%d c%d dist %.0f %s\n", (int)level.framenum, me, him, Distance(o, self->s.origin), ok ? "goes" : "none");
	return ok;
}

// A ladder of the opening's: from the foot of it the climb is
// botlib_moves.c's, and the piece's clock waits - then on from where the
// player stepped off. True while on it. A man in sight does not take the
// bot off it half way: it would hang there, or drop
static qboolean op_ladder(edict_t *self, int me, const op_run_t *r, int *t)
{
	if (op_bot[me].run >= op.nopen || op_bot[me].run < 0)
		return false;
	if (op_bot[me].lad) {
		const short *l = r->lad[op_bot[me].lad - 1];
		if (BOTLIB_LadderOn(self)) {
			if (level.framenum < op_bot[me].lad_until) {
				op_bot[me].t0 = level.framenum - l[0] * HZ / 10;
				*t = l[0];
				return true;
			}
			BOTLIB_LadderEnd(self);
			op_bot[me].lad = 0;
			op_let_go(self, me, "ladder");
			return false;
		}
		// up: the piece on from there
		if (getenv("DN_OP"))    // OP temporary
			gi.dprintf("OPLADUP %d c%d run %d at %.0f %.0f %.0f\n", (int)level.framenum, me, op_bot[me].run, self->s.origin[0], self->s.origin[1], self->s.origin[2]);
		op_bot[me].lad_done = op_bot[me].lad;
		op_bot[me].lad = 0;
		op_bot[me].lost = 0;
		op_bot[me].t0 = level.framenum - l[2] * HZ / 10;
		*t = l[2];
		return false;
	}
	if (op_bot[me].lad_done >= 2 || gi.cvar("bot_openladder", "1", 0)->value <= 0)
		return false;
	const short *l = r->lad[op_bot[me].lad_done];
	if (!l[0] || *t < l[0] - 3 || self->client->leg_damage)
		return false;
	vec3_t a, b;
	op_origin(&r->f[l[0]], a);
	op_origin(&r->f[l[2]], b);
	float dx = a[0] - self->s.origin[0], dy = a[1] - self->s.origin[1];
	if (*t > l[2] || dx * dx + dy * dy > 72 * 72 || self->s.origin[2] > a[2] + 64 || self->s.origin[2] < a[2] - 120)
		return false;
	if (self->bot.see_enemies && self->groundentity && !op_play_on(self, me, r, *t))
		return false;           // not up it yet, and a fight on: the let-go below
	op_bot[me].lad = op_bot[me].lad_done + 1;
	op_bot[me].lad_until = level.framenum + 5 * HZ;
	op_bot[me].t0 = level.framenum - l[0] * HZ / 10;
	*t = l[0];
	BOTLIB_LadderBegin(self, a, b, r->f[l[1]].o[2], r->f[(l[0] + l[1]) / 2].yaw * 0.1f);
	if (getenv("DN_OP"))    // OP temporary
		gi.dprintf("OPLAD %d c%d run %d foot %.0f %.0f %.0f top %.0f %.0f %.0f\n", (int)level.framenum, me, op_bot[me].run, a[0], a[1], a[2], b[0], b[1], b[2]);
	return true;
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
		BOTLIB_LadderEnd(self);
		op_bot[me].run = -1;
		op_bot[me].slow = op_bot[me].lad = 0;
		return false;
	}
	if (self->velocity[0] * self->velocity[0] + self->velocity[1] * self->velocity[1] < 50 * 50 && !self->bot.see_enemies)
		op_bot[me].slow++;
	else
		op_bot[me].slow = 0;
	if (BOTLIB_BandageHold(self) && self->groundentity) {
		if (op_bot[me].run >= 0)
			op_let_go(self, me, "bandage");
		fl_why[me] = 1;
		return false;
	}
	if (op_bot[me].run < 0) {
		if (lights_camera_action > 0)
			op_choose(self, me);
		else if (hurt_by_unseen(self) || dodge_on(self) || peek_on(self)) {
			fl_why[me] = 2;
			return false;       // its own feet and view for the moment
		}
		else if (shy_try(self, me))
			return true;
		else
			fl_choose(self, me);
		if (op_bot[me].run < 0)
			return false;
	}

	// (not out of an opening, "bot_openpush" 0: the round's first run is a
	// player's own from that spawn, his whole way to where he went - and
	// half of the openings still on his route 4 s in were let go within
	// the next second, 31% of all for a push called the moment ACTION!
	// came. An opening is played out, or ends on what the bot meets)
	if (!op_bot[me].lad && !op_bot[me].push_from && !(op_bot[me].run >= 0 && op_bot[me].run < op.nopen && !op_bot[me].approach && gi.cvar("bot_openpush", "0", 0)->value <= 0) &&
		op_push(self, me) && !self->bot.see_enemies && !(op_bot[me].plan_n && shy_of(self))) {
		op_let_go(self, me, "push");    // holding or wandering: go now
		op_bot[me].retry_at = 0;
		return false;
	}

	const op_run_t *r = &op.runs[op_bot[me].run];
	if (op_bot[me].approach) {
		// walking to the piece's start: there, it begins; held up, given up
		vec3_t a0;
		op_origin(&r->f[0], a0);
		qboolean on = op_play_on(self, me, r, -100);
		if (!on || level.framenum > op_bot[me].approach_until) {
			if (on && getenv("DN_OP"))  // APPR temporary
				gi.dprintf("APPREND %d c%d dx %.0f dy %.0f dz %.0f speed %.0f gnd %d walkable %d\n", (int)level.framenum, me, a0[0] - self->s.origin[0], a0[1] - self->s.origin[1], a0[2] - self->s.origin[2],
					sqrtf(self->velocity[0] * self->velocity[0] + self->velocity[1] * self->velocity[1]), self->groundentity != NULL, fl_walkable(self, a0));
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
			op_bot[me].lost = op_bot[me].resync = 0;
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
	if (op_ladder(self, me, r, &t))
		return true;
	if (op_bot[me].run < 0)
		return false;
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
	// behind the player's track on the way to his climb: waited for, not
	// let go. The piece runs by the clock, and a bot a little slower than
	// him came up to the jump off his track - 61 of the climbing pieces let
	// go before the climb were "lost" or "gone" within a second of it.
	// The track's clock is set back to where the bot is on it (2 s at most
	// a piece), on the ground, before the jump
	/*
	 * ...and behind him anywhere ("bot_opsync", 1; 3 s at most a piece).
	 * Of 105 openings in three games 55 were let go "lost" or "gone", a
	 * median 2.4-2.9 s in: 86% of those a body and more BEHIND him on his
	 * own track (a median 96 units; 61% as far beside it, cutting the
	 * bend he was round already), his hop chain at 485 u/s and the bot's
	 * at 420 - and the bot library's paths after it ran a median 121.
	 * Late on his route is still on his route.
	 */
	qboolean behind = off > 48 && op_bot[me].resync < 30 && gi.cvar("bot_opsync", "1", 0)->value > 0;
	// (not about his climb, "bot_climbcare" 1: there the clock was set back
	// onto his frames in the air again and again - the bot hung at the
	// ledge's face at 20 u/s, "following" a jump it had already missed.
	// Before the climb the rule below, on the ground; after it none)
	float carev = gi.cvar("bot_climbcare", "7", 0)->value;
	qboolean care = carev > 0;
	if (care && r->climb_t >= 0 && t >= r->climb_t - 15 && t <= r->climb_t + 25)
		behind = false;
	// 5: ...but before his takeoff the clock is set back as anywhere, when
	// he came at the climb hopping (in the air within 0.6 s before it): of
	// 277 openings lost, 136 were about a climb, 39 of them before the
	// takeoff a median 0.7 s - his hop chain at 650-800 u/s, the bot
	// behind it with nothing to bring it back
	if (carev >= 5 && r->climb_t >= 0 && t >= r->climb_t - 15 && t <= r->climb_t && off > 48 && op_bot[me].resync < 30 &&
		gi.cvar("bot_opsync", "1", 0)->value > 0 && op_hops_in(r))
		behind = true;
	/*
	 * 6: his climb planned along his own track, and the piece played on
	 * from where it lands (BOTLIB_TrackPlan: the piece's frames from the
	 * bot's to his landing are the track, the takeoff searched for by the
	 * moment). 4 hands the climb to the nearest learned jump and lets the
	 * piece go - the bot is off the player's route from its first climb
	 * on. Every climb of the piece, not its first alone: any jump of his
	 * that comes down 30 or more over its takeoff.
	 */
	if (op_bot[me].plan_j) {
		if (BOTLIB_PlanOn(self))
			return true;        // its commands are the bot's
		int j = op_bot[me].plan_j;
		op_bot[me].plan_j = 0;
		vec3_t land, sh;
		op_origin(&r->f[min(j, r->n - 1)], land);
		op_shift(self, me, min(j, r->n - 1), sh);
		VectorAdd(land, sh, land);
		float dxy = sqrtf((land[0] - self->s.origin[0]) * (land[0] - self->s.origin[0]) + (land[1] - self->s.origin[1]) * (land[1] - self->s.origin[1]));
		qboolean made = dxy < 72 && fabsf(land[2] - self->s.origin[2]) < 28;
		if (getenv("DN_OP"))    // OP temporary
			gi.dprintf("OPCLIMB %d c%d run %d k %d j %d made %d off %.0f dz %.0f t %d\n", (int)level.framenum, me, op_bot[me].run, op_bot[me].plan_k, j, made, dxy, self->s.origin[2] - land[2], t);
		if (made && j + 1 < r->n) {
			// the piece's clock to his landing: on from there
			op_bot[me].t0 = level.framenum - j * HZ / 10;
			op_bot[me].lost = 0;
			return true;
		}
	}
	if (carev >= 6 && (self->groundentity || carev >= 7) && !BOTLIB_PlanOn(self)) {
		// his next takeoff for a climb, within 0.6 s (7: for any jump - a
		// hop chain to where he is down for good, 2.4 s of it at most)
		int k = -1, j = -1;
		for (int q = max(t - 1, 0); q <= t + 6 && q + 2 < r->n && k < 0; q++) {
			if (!(r->f[q].flags & OPF_GROUND) || (r->f[q + 1].flags & OPF_GROUND))
				continue;
			if (carev >= 7) {
				int e = q + 2;
				while (e + 1 < r->n && e < q + 24 && !((r->f[e].flags & OPF_GROUND) && (r->f[e + 1].flags & OPF_GROUND)))
					e++;
				if (!(r->f[e].flags & OPF_GROUND)) {
					// not down within it: to its last bounce
					while (e > q + 2 && !(r->f[e].flags & OPF_GROUND))
						e--;
				}
				if (e > q + 1 && (r->f[e].flags & OPF_GROUND)) {
					k = q;
					j = e;
				}
				break;
			}
			int e = q + 1;
			float top = r->f[q].o[2];
			while (e < r->n && e < q + 20 && (!(r->f[e].flags & OPF_GROUND) || r->f[e].o[2] - r->f[q].o[2] < 30)) {
				if (r->f[e].o[2] > top)
					top = r->f[e].o[2];
				if ((r->f[e].flags & OPF_GROUND) && r->f[e].o[2] < top - 30 && r->f[e].o[2] - r->f[q].o[2] < 12)
					break;      // down again on its own floor: a hop, no climb
				e++;
			}
			if (e < r->n && e < q + 20 && (r->f[e].flags & OPF_GROUND) && r->f[e].o[2] - r->f[q].o[2] >= 30) {
				k = q;
				j = e;
			}
		}
		if (k >= 0 && op_bot[me].plan_k != k + op_bot[me].run * 1000)
			op_bot[me].plan_tries = 0;
		if (k >= 0 && op_bot[me].plan_tries < (int)gi.cvar("bot_climbplans", "3", 0)->value) {
			static float pts[64][3];
			int n = 0;
			for (int q = max(t - 2, 0); q <= j && n < 64; q++, n++) {
				vec3_t sh;
				op_origin(&r->f[q], pts[n]);
				op_shift(self, me, q, sh);
				VectorAdd(pts[n], sh, pts[n]);
			}
			op_bot[me].plan_k = k + op_bot[me].run * 1000;
			op_bot[me].plan_tries++;
			if (BOTLIB_TrackPlan(self, (const float (*)[3])pts, n, k - max(t - 2, 0), j - min(t, k), -op_bot[me].run - 1)) {
				op_bot[me].plan_j = j;
				return true;
			}
		}
	}
	// 3: his run-up, then the jump planned - the climb handed to the nav
	// graph before his takeoff, not after his jump has failed
	if (carev >= 3 && carev < 4 && r->climb_t >= 0 && t >= r->climb_t - 4 && t <= r->climb_t && self->groundentity) {
		int j = r->climb_t + 1;
		while (j < r->n && !(r->f[j].flags & OPF_GROUND))
			j++;
		vec3_t land;
		if (j < r->n && (op_origin(&r->f[j], land), tv_nearest_node(land, 96) != INVALID)) {
			op_let_go(self, me, "handoff");
			op_climb_handoff(self, me, r, t);
			return false;
		}
	}
	// 4: his run-up, then the learned jump planned from where the bot
	// stands (BOTLIB_MoveStartAt) - one search a piece; none found, his keys
	if (carev >= 4 && r->climb_t >= 0 && t >= r->climb_t - 6 && t <= r->climb_t + 1 && self->groundentity &&
		!(climb_tried[me].run == op_bot[me].run && climb_tried[me].t0 == op_bot[me].t0)) {
		int j = r->climb_t + 1;
		while (j < r->n && !(r->f[j].flags & OPF_GROUND))
			j++;
		if (j < r->n) {
			vec3_t land, take, sh;
			qboolean tried;
			op_origin(&r->f[j], land);
			op_origin(&r->f[r->climb_t], take);
			op_shift(self, me, r->climb_t, sh);
			VectorAdd(take, sh, take);
			if (BOTLIB_MoveStartAt(self, take, land, &tried)) {
				op_let_go(self, me, "planned");
				return false;
			}
			if (tried) {
				climb_tried[me].run = op_bot[me].run;
				climb_tried[me].t0 = op_bot[me].t0;
			}
		}
	}
	// 2: at his takeoff where he took off - a body behind him is a jump
	// that meets the ledge's edge at another point of its rise
	float sync_off = carev >= 2 && carev < 3 && r->climb_t >= 0 && t >= r->climb_t - 6 ? 10 : 32;
	if (behind || (r->climb_t >= 0 && t >= r->climb_t - 15 && t <= r->climb_t && off > sync_off && self->groundentity &&
		op_bot[me].resync < 20 && gi.cvar("bot_climbsync", "1", 0)->value > 0 &&
		(op_bot[me].resync < 4 || self->velocity[0] * self->velocity[0] + self->velocity[1] * self->velocity[1] > 50 * 50))) {
		// (not for one that is stopped - by a ladder's pole, two seconds)
		int best = t;
		float bd = off;
		for (int k = max(0, t - 15); k < t; k++) {
			vec3_t ak, sh;
			op_origin(&r->f[k], ak);
			op_shift(self, me, k, sh);
			VectorAdd(ak, sh, ak);
			float dk = Distance(ak, self->s.origin);
			if (dk < bd) {
				bd = dk;
				best = k;
			}
		}
		if (best < t && bd < off * 0.7f) {
			if (getenv("DN_OP"))    // OP temporary
				gi.dprintf("OPSYNC %d c%d run %d t %d to %d off %.0f to %.0f climb %d\n", (int)level.framenum, me, op_bot[me].run, t, best, off, bd, !behind);
			op_bot[me].resync += t - best;
			op_bot[me].t0 += (t - best) * HZ / 10;
			t = best;
			op_origin(&r->f[t], at);
			vec3_t sh;
			op_shift(self, me, t, sh);
			VectorAdd(at, sh, at);
			off = bd;
			op_bot[me].lost = 0;
		}
	}
	if (getenv("DN_OP")) {  // OP temporary
		vec3_t nx;
		op_origin(&r->f[min(t + 1, r->n - 1)], nx);
		float tx = nx[0] - r->f[t].o[0], ty = nx[1] - r->f[t].o[1], tl = sqrtf(tx * tx + ty * ty);
		float ex = self->s.origin[0] - at[0], ey = self->s.origin[1] - at[1];
		gi.dprintf("OPF %d c%d run %d t %d off %.0f gnd %d rgnd %d speed %.0f dz %.0f along %.0f lat %.0f pspeed %.0f\n", (int)level.framenum, me, op_bot[me].run, t, off, self->groundentity != NULL, r->f[t].flags & 1, VectorLength(tv(self->velocity[0], self->velocity[1], 0)),
			self->s.origin[2] - at[2], tl > 1 ? (ex * tx + ey * ty) / tl : 0, tl > 1 ? (ex * ty - ey * tx) / tl : sqrtf(ex * ex + ey * ey), tl * 10);
	}
	if (off > OP_GONE) {
		op_let_go(self, me, "gone");
		op_climb_handoff(self, me, r, t);
		return false;
	}
	op_bot[me].lost = off > OP_LOST ? op_bot[me].lost + 1 : 0;
	if (op_bot[me].lost >= OP_LOST_FRAMES) {
		op_let_go(self, me, "lost");
		op_climb_handoff(self, me, r, t);
		return false;
	}
	if (op_ledge(self, r, t)) {
		op_let_go(self, me, "ledge");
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
static qboolean bp_one;     // one step of the frame's, not all of them (BOTLIB_OpeningSubstep)
static struct { int frame; vec3_t vd; qboolean still; } op_sub[MAX_CLIENTS + 1];

float BOTLIB_BestPush(const vec3_t v, const vec3_t vd, qboolean ground, vec3_t wish)
{
	cvar_t *subs = gi.cvar("bot_substeps", "8", 0);
	int steps = subs->value >= 1 ? (int)subs->value : 1;
	float dt = 1.0f / HZ / steps;
	if (bp_one)
		steps = 1;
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

float BOTLIB_BestPush1(const vec3_t v, const vec3_t vd, qboolean ground, vec3_t wish)
{
	qboolean was = bp_one;
	bp_one = true;
	float k = BOTLIB_BestPush(v, vd, ground, wish);
	bp_one = was;
	return k;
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
	if (BOTLIB_RealKeys(self))
		return;     // the keys alone (BOTLIB_OpeningRun): no velocity set here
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
	if (op_bot[me].lad && BOTLIB_LadderRun(self, bi, ucmd))
		return;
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
		op_bot[me].view_src = 4;
		float want = RAD2DEG(atan2f(to[1], to[0]));
		float turn = anglemod(want - bi->viewangles[YAW] + 180) - 180;
		turn = turn > 40 ? 40 : turn < -40 ? -40 : turn;
		bi->viewangles[YAW] = anglemod(bi->viewangles[YAW] + turn);
		bi->viewangles[PITCH] = 0;
		BOTLIB_ViewWatch(self, bi, NULL);
		ucmd->angles[YAW] = ANGLE2SHORT(bi->viewangles[YAW]);
		ucmd->angles[PITCH] = ANGLE2SHORT(bi->viewangles[PITCH]);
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
	float lk[8] = { 0 };    // LOOKSRC temporary
	if (self->bot.see_enemies && self->enemy) {
		// an opening kept through a fight: the bot library's aim stays,
		// the feet are his (the keys are worked out from the view below)
		op_bot[me].view_run = -1;
		op_bot[me].view_src = 5;
	} else if (op_bot[me].plan_n && op_bot[me].plan_i == op_bot[me].plan_n - 1) {
		vec3_t d, ang;
		VectorSubtract(op_bot[me].plan_look, self->s.origin, d);
		op_bot[me].view_src = 3;
		vectoangles(d, ang);
		float turn = anglemod(ang[YAW] - bi->viewangles[YAW] + 180) - 180;
		turn = turn > 40 ? 40 : turn < -40 ? -40 : turn;
		bi->viewangles[YAW] = anglemod(bi->viewangles[YAW] + turn);
		bi->viewangles[PITCH] = ang[PITCH] > 180 ? ang[PITCH] - 360 : ang[PITCH];
	} else if (op_heard(self, hear_ang)) {
		// his feet, but its eyes on the steps it hears (op_heard); his view
		// blended back in after
		op_bot[me].view_src = 2;
		float turn = anglemod(hear_ang[YAW] - bi->viewangles[YAW] + 180) - 180;
		turn *= 0.8f;
		turn = turn > 90 ? 90 : turn < -90 ? -90 : turn;
		bi->viewangles[YAW] = anglemod(bi->viewangles[YAW] + turn);
		float p0 = bi->viewangles[PITCH] > 180 ? bi->viewangles[PITCH] - 360 : bi->viewangles[PITCH];
		bi->viewangles[PITCH] = p0 + (hear_ang[PITCH] - p0) * 0.5f;
		op_bot[me].view_run = -1;
	} else {
		// his view - from the bot's own, blended in: a piece taken up
		// does not snap the view round to where he looked
		op_bot[me].view_src = 1;
		if (op_bot[me].view_run != op_bot[me].run || op_bot[me].view_t0 != op_bot[me].t0) {
			op_bot[me].view_run = op_bot[me].run;
			op_bot[me].view_t0 = op_bot[me].t0;
			float p0 = bi->viewangles[PITCH] > 180 ? bi->viewangles[PITCH] - 360 : bi->viewangles[PITCH];
			op_bot[me].view_dyaw = anglemod(bi->viewangles[YAW] - fk->yaw * 0.1f + 180) - 180;
			op_bot[me].view_dpitch = p0 - fk->pitch * 0.1f;
		}
		op_bot[me].view_dyaw *= 0.55f;
		op_bot[me].view_dpitch *= 0.55f;
		if (BOTLIB_HandOn())
			op_bot[me].view_dyaw = op_bot[me].view_dpitch = 0;      // (the hand turns it on to his)
		bi->viewangles[YAW] = anglemod(fk->yaw * 0.1f + op_bot[me].view_dyaw);
		bi->viewangles[PITCH] = fk->pitch * 0.1f + op_bot[me].view_dpitch;
		lk[0] = bi->viewangles[YAW]; lk[1] = bi->viewangles[PITCH];    // LOOKSRC temporary
		// turned part way to where the enemy comes from this round: his
		// view was for wherever they came from in his
		// ("bot_opview", 2: his own view, whole. The two turns below
		// took it over 10 degrees off his in six frames of ten each - the
		// view sent was within 10 of his in 24% of a piece's frames and
		// over 30 off in half, and looked down 5 degrees and more in 31%
		// where his did in 47%. 1: his view in a piece of a round with
		// the enemy where it is now, which is where he was looking out
		// for them; still toward a man known of. 0: as before.)
		vec3_t threat;
		float tw;
		int opview = (int)gi.cvar("bot_opview", "2", 0)->value;
		if (getenv("DN_OPV") && self->client && self->client->resp.team != atoi(getenv("DN_OPV")))    // A/B temporary: only this team
			opview = 0;
		qboolean his_side = r->side >= 0 && r->side == op_side_now(self);
		if (!(opview >= 2 || (opview == 1 && his_side)) && tv_view(self, threat, &tw)) {
			vec3_t va = { bi->viewangles[PITCH], bi->viewangles[YAW], 0 };
			tv_mix(va, threat, tw);
			bi->viewangles[YAW] = anglemod(va[YAW]);
			bi->viewangles[PITCH] = va[PITCH];
		}
		lk[2] = bi->viewangles[YAW]; lk[3] = bi->viewangles[PITCH];
		// and toward a man heard or lost from sight lately (km_look)
		vec3_t known;
		float kw;
		if (opview < 2 && km_look(self, known, &kw)) {
			vec3_t va = { bi->viewangles[PITCH], bi->viewangles[YAW], 0 };
			tv_mix(va, known, kw);
			bi->viewangles[YAW] = anglemod(va[YAW]);
			bi->viewangles[PITCH] = va[PITCH];
		}
	}
	lk[4] = bi->viewangles[YAW]; lk[5] = bi->viewangles[PITCH];
	if (op_bot[me].view_src == 1) {
		// his own turn this frame: the frame before of the same piece
		static struct { int run, k, at; } ow[MAX_CLIENTS + 1];
		float hy = 0, hp = 0;
		if (ow[me].at == level.framenum - 1 && ow[me].run == op_bot[me].run && ow[me].k == k - 1 && k >= 1) {
			hy = anglemod((fk->yaw - r->f[k - 1].yaw) * 0.1f + 180) - 180;
			hp = (fk->pitch - r->f[k - 1].pitch) * 0.1f;
		}
		ow[me].at = level.framenum;
		ow[me].run = op_bot[me].run;
		ow[me].k = k;
		BOTLIB_HandOwn(self, hy, hp);
	}
	// (his own view, whole: at a wall where his was - one frame in ten, as the players' are)
	if (op_bot[me].view_src != 5 && !(op_bot[me].view_src == 1 && gi.cvar("bot_opview", "2", 0)->value >= 2 && !(getenv("DN_OPV") && self->client && self->client->resp.team != atoi(getenv("DN_OPV")))))
		BOTLIB_ViewOffWall(self, bi, NULL);
	lk[6] = bi->viewangles[YAW]; lk[7] = bi->viewangles[PITCH];
	BOTLIB_ViewWatch(self, bi, NULL);
	if (getenv("DN_OP"))    // LOOKSRC temporary
		gi.dprintf("LOOKSRC %d c%d src %d side %d his %.0f %.0f blend %.0f %.0f way %.0f %.0f known %.0f %.0f wall %.0f %.0f watch %.0f %.0f\n", (int)level.framenum, me, op_bot[me].view_src, r->side >= 0 && r->side == op_side_now(self),
			fk->yaw * 0.1f, fk->pitch * 0.1f, lk[0], lk[1], lk[2], lk[3], lk[4], lk[5], lk[6], lk[7], bi->viewangles[YAW], bi->viewangles[PITCH]);
	ucmd->angles[YAW] = ANGLE2SHORT(bi->viewangles[YAW]);
	ucmd->angles[PITCH] = ANGLE2SHORT(bi->viewangles[PITCH]);

	// the velocity he had over the next frame, and the way back onto his track
	vec3_t back = { (pt[0] - self->s.origin[0]) * OP_CATCH_UP, (pt[1] - self->s.origin[1]) * OP_CATCH_UP, 0 };
	// with the tracking on, it puts the bot back on his track already: the
	// keys pulling back as well overshot, and the bot shook (acceleration
	// turning about in 46% of frames in a piece, players' 25%)
	if (gi.cvar("bot_track", "2", 0)->value >= 2 && gi.cvar("bot_track_smooth", "1", 0)->value > 0 &&
		!(self->groundentity && gi.cvar("bot_groundphysics", "1", 0)->value > 0) && !BOTLIB_RealKeys(self))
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
	op_sub[me].frame = level.framenum;
	VectorCopy(vd, op_sub[me].vd);
	op_sub[me].still = want < 15;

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
		else if (!(ft->flags & OPF_GROUND) && !(fk->flags & OPF_GROUND) && v[0] * v[0] + v[1] * v[1] > 320 * 320 &&
			gi.cvar("bot_hopland", "1", 0)->value > 0 &&
			!(r->climb_t >= 0 && t >= r->climb_t - 12 && t <= r->climb_t && gi.cvar("bot_climbcare", "7", 0)->value > 0 &&
			  !(gi.cvar("bot_climbcare", "7", 0)->value >= 5 && op_hops_in(r)))) {
			// (5: unless he hopped into the climb himself - then a bot that
			// does not hop runs the last of it under him, 706 u/s to 479)
			// (not in the second before his climb: a hop of its own there had
			// the bot in the air at his takeoff, 30% of the climbs it failed)
			/*
			 * Down at a hop chain's speed with him still in the air: up
			 * again at once, as a player who holds his jump ("bot_hopland").
			 * The hop through a landing is armed in the air, for a landing
			 * inside the frame; one made on its last step, or out of step
			 * with his, left the bot running under him - 606 u/s to 402 in
			 * a tenth of a second of the floor's friction, and his track
			 * lost for good. Only where he comes down level with it soon
			 * (not his drop off a roof).
			 */
			for (int j = k; j < r->n && j <= k + 8; j++)
				if (r->f[j].flags & OPF_GROUND) {
					if (fabsf(r->f[j].o[2] - self->s.origin[2]) < 40) {
						ucmd->upmove = SPEED_RUN;
						if (getenv("DN_OP"))    // OP temporary
							gi.dprintf("HOPLAND %d c%d t %d speed %.0f\n", (int)level.framenum, me, t, VectorLength(v));
					}
					break;
				}
		}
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

	// ...or the keys of looking ahead along his track (BOTLIB_TrackFollow):
	// they take the frame's steps over, under the view set above
	if (!op_bot[me].plan_j) {
		static float pts[8][3];
		int n = 0;
		for (int h = 0; h < 8 && t + 1 + h < r->n; h++, n++) {
			vec3_t sh;
			op_origin(&r->f[t + 1 + h], pts[n]);
			op_shift(self, me, t + 1 + h, sh);
			VectorAdd(pts[n], sh, pts[n]);
		}
		if (n > 0)
			BOTLIB_TrackFollow(self, (const float (*)[3])pts, n, (fk->flags & OPF_CROUCH) != 0);
	}
}

/*
 * The keys of a piece chosen afresh for each step of the frame
 * ("bot_substrafe", 1), from the velocity the step before left: a player
 * turns his strafe through a tenth of a second, the bot held one
 * direction for all of it - and came to his takeoffs at 300-310 u/s to
 * his 351, under the ledge his jump made. The step's own best push
 * toward the same velocity wanted (BOTLIB_BestPush, one step of it).
 */
void BOTLIB_OpeningSubstep(edict_t *self, usercmd_t *ucmd)
{
	int me = self - g_edicts;
	if (me < 1 || me > MAX_CLIENTS || op_sub[me].frame != level.framenum || op_bot[me].run < 0 || op_bot[me].approach || op_bot[me].lad ||
		gi.cvar("bot_substrafe", "1", 0)->value <= 0)
		return;
	if (self->groundentity && op_sub[me].still)
		return;
	vec3_t v = { self->velocity[0], self->velocity[1], 0 }, wish;
	bp_one = true;
	float keys = BOTLIB_BestPush(v, op_sub[me].vd, self->groundentity != NULL, wish);
	bp_one = false;
	vec3_t angles = { 0, SHORT2ANGLE(ucmd->angles[YAW] + self->client->ps.pmove.delta_angles[YAW]), 0 }, forward, right;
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

// FALL temporary: what a bot was doing when it took falling damage
int BOTLIB_FallWhy(int me);
void BOTLIB_FallNote(edict_t *self, int damage)
{
	if (!getenv("DN_OP"))
		return;
	int me = self - g_edicts;
	if (me < 1 || me > MAX_CLIENTS)
		return;
	int cur = self->bot.current_node, nxt = self->bot.next_node, lt = -1;
	float cz = 0, nz = 0;
	if (cur >= 0 && cur < numnodes) {
		cz = nodes[cur].origin[2];
		for (int i = 0; i < nodes[cur].num_links; i++)
			if (nodes[cur].links[i].targetNode == nxt)
				lt = nodes[cur].links[i].targetNodeType;
	}
	if (nxt >= 0 && nxt < numnodes)
		nz = nodes[nxt].origin[2];
	vec3_t fl;
	gi.dprintf("FALL %d c%d dmg %d at %.0f %.0f %.0f op %d run %d t %d mv %d state %d cur %d (z %.0f) nxt %d (z %.0f) link %d see %d flee %d ledge %d perch %d hp %d guard %d\n",
		(int)level.framenum, me, damage, self->s.origin[0], self->s.origin[1], self->s.origin[2],
		BOTLIB_OpeningActive(self), op_bot[me].run, op_bot[me].run >= 0 ? op_time(op_bot[me].t0) : -1, BOTLIB_MoveBusy(self), self->bot.state,
		cur, cz, nxt, nz, lt, self->bot.see_enemies, BOTLIB_FleeFrom(self, fl), op_bot[me].ledge_until > level.framenum, op_bot[me].perch_until > level.framenum, self->health, BOTLIB_FallWhy(me));
}
