/*
 * The players' opening routes, for the bots
 *
 * bots/nav/<map>.routes ("sv nav_routes", botlib_demonav.c) holds where
 * the players ran from each spawn at the start of a round, folded by how
 * many ran the same way. A bot standing on a spawn at round start picks
 * one of the routes that leave from there, as often as the players ran
 * it, and gets the whole of it as its path: from node to node through the
 * points the players touched the ground at, joined by the bot library's
 * own path search. Once there, it picks goals as it always did.
 *
 *   bot_routes    the chance a bot takes a route when one leaves its spawn (0.9)
 */

#include "../g_local.h"
#include "../acesrc/acebot.h"
#include "botlib.h"

#define RT_START_XY     96      // a route leaves from here if it starts this near
#define RT_START_Z      40
#define RT_WAYPOINT     96      // a node of the path every this far along the route
#define RT_NODE_NEAR    80      // the node a point stands for
#define RT_DETOUR       2.5f    // a joining path longer than this many times the straight line: skip the point
#define RT_TIME         3       // seconds after ACTION! a route can still be taken

typedef struct {
	int     count;
	int     npoints;
	int     delay;          // frames (10 Hz) from LIGHTS until the players left the spawn
	vec3_t  *points;
} rt_route_t;

static struct {
	char        map[MAX_QPATH];
	qboolean    tried;
	rt_route_t  *routes;
	int         count;
	vec3_t      *points;
} rt;

static int rt_taken[MAX_CLIENTS + 1];   // the route each bot took last, -1 none
static int rt_taken_at[MAX_CLIENTS + 1];        // and the frame: this round's if recent
static int rt_leave[MAX_CLIENTS + 1];           // the frame it leaves the spawn at

// when to leave the spawn: when the players running it did, counted from
// LIGHTS (43 countdown frames at 10 Hz, ACTION! at 1)
static int BOTLIB_RouteLeaveFrame(const rt_route_t *route)
{
	int lights_left = lights_camera_action > 0 ? 43 - lights_camera_action : 43;  // frames since LIGHTS
	int wait = route->delay - lights_left;
	if (wait < 0)
		wait = 0;
	return level.framenum + wait * HZ / 10;
}

// The spawn wait, for a bot leaving on a route: the frame it may go, or -1
int BOTLIB_RouteWait(edict_t *self)
{
	int me = self - g_edicts;
	if (me < 1 || me > MAX_CLIENTS || rt_taken[me] < 0 || level.framenum - rt_taken_at[me] > 5 * HZ)
		return -1;
	return rt_leave[me];
}

static void RT_Free(void)
{
	free(rt.routes);
	free(rt.points);
	memset(&rt, 0, sizeof(rt));
}

static void RT_Load(void)
{
	char path[MAX_OSPATH];
	cvar_t *game = gi.cvar("game", "action", 0), *botdir = gi.cvar("botdir", "bots", 0);
	FILE *f;
	int cap = 0, pcap = 0, npts = 0;
	char line[16384];

	if (rt.tried && !strcmp(rt.map, level.mapname))
		return;
	RT_Free();
	rt.tried = true;
	Q_strlcpy(rt.map, level.mapname, sizeof(rt.map));
	for (int i = 0; i <= MAX_CLIENTS; i++)
		rt_taken[i] = -1;

	Q_snprintf(path, sizeof(path), "./%s/%s/nav/%s.routes", game->string[0] ? game->string : "action", botdir->string, level.mapname);
	if (!(f = fopen(path, "r")))
		return;
	while (fgets(line, sizeof(line), f)) {
		char *p = line, *e;
		if (line[0] == '/' || line[0] == '\n')
			continue;
		int count = strtol(p, &e, 10), n = strtol(e, &p, 10), delay = strtol(p, &e, 10);
		p = e;
		if (count <= 0 || n < 2)
			continue;
		if (rt.count == cap) {
			cap = cap ? cap * 2 : 64;
			rt.routes = realloc(rt.routes, sizeof(*rt.routes) * cap);
		}
		if (npts + n > pcap) {
			while (npts + n > pcap)
				pcap = pcap ? pcap * 2 : 1024;
			rt.points = realloc(rt.points, sizeof(*rt.points) * pcap);
		}
		int got = 0;
		qboolean bad = false;
		for (; got < n && !bad; got++) {
			for (int k = 0; k < 3 && !bad; k++) {
				rt.points[npts + got][k] = strtof(p, &e);
				bad = e == p;
				p = e;
			}
		}
		if (bad)
			got--;
		if (got < 2)
			continue;
		rt.routes[rt.count].count = count;
		rt.routes[rt.count].npoints = got;
		rt.routes[rt.count].delay = delay;
		rt.routes[rt.count].points = (vec3_t *)(intptr_t)npts;    // an offset until the points stop moving
		rt.count++;
		npts += got;
	}
	fclose(f);
	for (int i = 0; i < rt.count; i++)
		rt.routes[i].points = rt.points + (intptr_t)rt.routes[i].points;
	gi.dprintf("%s: %d opening routes for %s\n", __func__, rt.count, level.mapname);
}

// the node standing for a point of a route: the nearest in sight of it
static int RT_Node(const vec3_t p)
{
	int best = INVALID;
	float best_d = RT_NODE_NEAR;

	for (int i = 0; i < numnodes; i++) {
		if (!nodes[i].inuse || nodes[i].type == NODE_LADDER || nodes[i].type == NODE_LADDER_UP ||
		    nodes[i].type == NODE_LADDER_DOWN || nodes[i].type == NODE_POI_LOOKAT)
			continue;
		float d = Distance(nodes[i].origin, p);
		if (d >= best_d)
			continue;
		trace_t tr = gi.trace((float *)p, NULL, NULL, nodes[i].origin, NULL, MASK_PLAYERSOLID);
		if (tr.fraction < 1)
			continue;
		best = i;
		best_d = d;
	}
	return best;
}


// A* over the nodes' links, from `from` to `to`, giving up past `limit`
// (botlib's own search skips busy nodes at random and fails often over a
// few hundred units). The path, `from` left out, into out[]: its length,
// 0 if none.
static int RT_Path(int from, int to, float limit, int *out, int max)
{
	static float *g;
	static int *prev, *heap, *stamp, cap, run;
	int hn = 0;

	if (cap < numnodes) {
		free(g); free(prev); free(heap); free(stamp);
		cap = numnodes;
		g = malloc(sizeof(*g) * cap);
		prev = malloc(sizeof(*prev) * cap);
		heap = malloc(sizeof(*heap) * cap * 4);
		stamp = calloc(cap, sizeof(*stamp));
		run = 0;
	}
	if (!g || !prev || !heap || !stamp)
		return 0;
	run++;

#define RT_F(n) (g[n] + Distance(nodes[n].origin, nodes[to].origin))
	stamp[from] = run;
	g[from] = 0;
	prev[from] = INVALID;
	heap[hn++] = from;
	while (hn) {
		// pop the lowest f
		int n = heap[0];
		heap[0] = heap[--hn];
		for (int i = 0;;) {
			int l = i * 2 + 1, r = l + 1, m = i;
			if (l < hn && RT_F(heap[l]) < RT_F(heap[m])) m = l;
			if (r < hn && RT_F(heap[r]) < RT_F(heap[m])) m = r;
			if (m == i) break;
			int t = heap[i]; heap[i] = heap[m]; heap[m] = t;
			i = m;
		}
		if (n == to) {
			int len = 0;
			for (int k = to; k != from && k != INVALID; k = prev[k])
				len++;
			if (len > max)
				return 0;
			for (int k = to, i = len - 1; k != from && k != INVALID; k = prev[k], i--)
				out[i] = k;
			return len;
		}
		if (RT_F(n) > limit)
			return 0;
		for (int l = 0; l < nodes[n].num_links; l++) {
			int t = nodes[n].links[l].targetNode;
			if (t < 0 || t >= numnodes || !nodes[t].inuse || nodes[n].links[l].targetNodeType == NODE_POI_LOOKAT)
				continue;
			float ng = g[n] + Distance(nodes[n].origin, nodes[t].origin);
			if (stamp[t] == run && g[t] <= ng)
				continue;
			stamp[t] = run;
			g[t] = ng;
			prev[t] = n;
			if (hn >= cap * 4)
				continue;
			int i = hn++;
			heap[i] = t;
			while (i > 0 && RT_F(heap[(i - 1) / 2]) > RT_F(heap[i])) {
				int pi = (i - 1) / 2, tmp = heap[i];
				heap[i] = heap[pi]; heap[pi] = tmp;
				i = pi;
			}
		}
	}
#undef RT_F
	return 0;
}

// a route from where the bot stands, as often as the players ran it; the
// teammates' routes this round left to the others where there is a choice
static int RT_Pick(edict_t *self)
{
	int cand[256], ncand = 0, total = 0, free_total = 0;
	int me = self - g_edicts;

	for (int i = 0; i < rt.count && ncand < (int)q_countof(cand); i++) {
		const float *s = rt.routes[i].points[0];
		float dx = s[0] - self->s.origin[0], dy = s[1] - self->s.origin[1];
		if (dx * dx + dy * dy > RT_START_XY * RT_START_XY || fabsf(s[2] - self->s.origin[2]) > RT_START_Z)
			continue;
		cand[ncand++] = i;
		total += rt.routes[i].count;
	}
	if (!ncand)
		return -1;

	qboolean taken[256] = { false };
	for (int c = 0; c < ncand; c++) {
		for (int p = 1; p <= game.maxclients; p++) {
			edict_t *o = g_edicts + p;
			if (p != me && o->inuse && rt_taken[p] == cand[c] && level.framenum - rt_taken_at[p] < 20 * HZ && OnSameTeam(self, o)) {
				taken[c] = true;
				break;
			}
		}
		if (!taken[c])
			free_total += rt.routes[cand[c]].count;
	}
	qboolean use_free = free_total > 0;
	int r = rand() % (use_free ? free_total : total);
	for (int c = 0; c < ncand; c++) {
		if (use_free && taken[c])
			continue;
		r -= rt.routes[cand[c]].count;
		if (r < 0)
			return cand[c];
	}
	return cand[ncand - 1];
}

qboolean BOTLIB_RouteGoal(edict_t *self)
{
	static cvar_t *bot_routes;
	static int list[MAX_NODELIST];
	int me = self - g_edicts;

	if (!bot_routes)
		bot_routes = gi.cvar("bot_routes", "0.9", 0);
	if (!teamplay->value || bot_routes->value <= 0 || numnodes <= 0)
		return false;
	if (!lights_camera_action && (!team_round_going || current_round_length > RT_TIME * HZ))
		return false;
	RT_Load();
	if (!rt.count || me < 1 || me > MAX_CLIENTS)
		return false;
	if (random() >= bot_routes->value)
		return false;

	int pick = RT_Pick(self);
	if (pick < 0)
		return false;
	const rt_route_t *route = &rt.routes[pick];

	int start = ACEND_FindClosestReachableNode(self, NODE_DENSITY, NODE_ALL);
	if (start == INVALID)
		return false;

	int count = 0, at = start;
	float since = 0;
	for (int p = 1; p < route->npoints; p++) {
		since += Distance(route->points[p - 1], route->points[p]);
		if (since < RT_WAYPOINT && p < route->npoints - 1)
			continue;
		since = 0;
		int n = RT_Node(route->points[p]);
		if (n == INVALID || n == at)
			continue;
		float straight = Distance(nodes[at].origin, nodes[n].origin);
		int seg = RT_Path(at, n, straight * RT_DETOUR + 64, list + count, MAX_NODELIST - 1 - count);
		if (!seg)
			continue;       // none, or round about: the players went another way here
		count += seg;
		at = n;
	}
	if (count < 2)
		return false;

	// the whole route as the path
	AntInitSearch(self);
	for (int i = 0; i < count; i++)
		SLLpush_back(&self->pathList, list[i]);
	memcpy(self->bot.node_list, list, count * sizeof(int));
	self->bot.node_list_count = count;
	self->bot.node_list_current = 0;
	self->bot.current_node = start;
	self->bot.next_node = list[0];
	self->bot.goal_node = list[count - 1];
	self->bot.node_random_path = false;
	self->bot.node_travel_time = 0;
	self->node_timeout = 0;
	self->bot.state = BOT_MOVE_STATE_MOVE;
	rt_taken[me] = pick;
	rt_taken_at[me] = level.framenum;
	rt_leave[me] = BOTLIB_RouteLeaveFrame(route);
	if (self->just_spawned_go)
		self->just_spawned_timeout = rt_leave[me];
	return true;
}
