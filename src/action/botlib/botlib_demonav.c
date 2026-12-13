/*
 * Bot navigation from demos: "sv nav_demos [count]"
 *
 * Every player's movement in the map's .mvd2 demos (demos/, read with the
 * shared mvdpath parser) is walked frame by frame against the loaded map.
 * Where a player stood - on the ground, on a ladder, in water - a node is
 * placed, unless one is already near; where he went from one node to the
 * next, a link is made with the move it took: a walk, a crouch, a drop, a
 * jump, a ladder, or a long or high jump (strafe and double jumps) as a
 * NODE_JUMPPAD, the bots' launched jump - kept only where that launch,
 * replayed against the map, would get there. The result replaces the
 * nodes in memory; "sv nav_save" writes it, and the next load of the map
 * uses it.
 *
 * First version: per-frame samples at the server's 10 Hz, so a jump is
 * judged by where the player left the ground and where he landed, and by
 * how high he got in between.
 *
 * Tested 9 Dec 2026 on wfall and gangsta (64 demos each, 8 bots, 5 min,
 * against bot_navautogen): the links the players made are too long for
 * the bots - they hop, so a run is 150-470 units between ground contacts
 * - and the bots stand at launches, box jumps and pole ladders they cannot
 * do. What works is the defaults: the demos place the nodes (where people
 * actually go, upper floors included), the bot library's own linker joins
 * neighbours within 96 units, and the players' short drops (DC_Reachability
 * approves and types every link) join the levels. Cvars, read per run:
 *   nav_demos_link    0 the players' moves only, 1 the linker only, 2 both (2)
 *   nav_demos_dc      gate the players' moves through DC_Reachability (1)
 *   nav_demos_launch  keep JUMPPAD launches (0: the bots stall at them)
 *   nav_demos_ladder  keep ladder climbs (0: the bots cannot climb a pole)
 */

#include "../g_local.h"
#include "../acesrc/acebot.h"
#include "botlib.h"
#include "shared/mvdpath.h"

int DC_Reachability(int from, int to, vec3_t origin, vec3_t target, vec3_t normal); // botlib_nodes.c
#include <dirent.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define dn_mkdir(p) _mkdir(p)
#else
#define dn_mkdir(p) mkdir(p, 0755)
#endif

#define DN_MERGE_XY     48      // a stand within this of a node is that node
#define DN_MERGE_Z      28
#define DN_CELL         64      // spatial hash cell
#define DN_HASH         4096
#define DN_TELEPORT     160     // further in a frame: a respawn or a teleporter
#define DN_JUMP_RISE    12      // a rise in the air above this is a jump
#define DN_DROP         20      // landing this much lower without a jump: a drop
#define DN_MAX_DEMOS    64
#define DN_SHORT_XY     160     // nav_demos_link 2: the longest drop or jump kept

// nav_demos_link: 0 links the moves the players made, 1 places the nodes
// only and links them with the bot library's own linker (the one its
// autogen uses: neighbours within 96 units, by its reachability rules),
// 2 that and the players' ladders and short drops and jumps
static int dn_link_mode;

static const vec3_t dn_mins = { -16, -16, -24 };
static const vec3_t dn_maxs = { 16, 16, 32 };
static const vec3_t dn_cmaxs = { 16, 16, 4 };     // crouched

// spatial hash over the nodes, so a stand finds its node fast
static int dn_cell_head[DN_HASH];
static int *dn_next;            // per node
static int dn_next_alloc;

static struct {
    int demos, trails, samples;
    int nodes, links;
    int walk, crouch, drop, jump, longjump, highjump, ladder, water;
    int launch_rejected, walk_rejected, dc_rejected;
} dn;

static unsigned dn_hash(int cx, int cy, int cz)
{
    return ((unsigned)cx * 73856093u ^ (unsigned)cy * 19349663u ^ (unsigned)cz * 83492791u) % DN_HASH;
}

static void dn_cell(const vec3_t o, int *cx, int *cy, int *cz)
{
    *cx = (int)floorf(o[0] / DN_CELL);
    *cy = (int)floorf(o[1] / DN_CELL);
    *cz = (int)floorf(o[2] / DN_CELL);
}

static void dn_hash_add(int n)
{
    int cx, cy, cz;

    if (n >= dn_next_alloc) {
        int alloc = dn_next_alloc ? dn_next_alloc * 2 : 1024;
        while (alloc <= n)
            alloc *= 2;
        dn_next = realloc(dn_next, alloc * sizeof(int));
        dn_next_alloc = alloc;
    }
    dn_cell(nodes[n].origin, &cx, &cy, &cz);
    unsigned h = dn_hash(cx, cy, cz);
    dn_next[n] = dn_cell_head[h];
    dn_cell_head[h] = n;
}

static qboolean dn_clear_line(const vec3_t a, const vec3_t b)
{
    // a small box, raised a step: a stair between two stands is no wall
    static const vec3_t mins = { -8, -8, 0 }, maxs = { 8, 8, 8 };
    vec3_t ra, rb;
    trace_t tr;

    VectorCopy(a, ra);
    VectorCopy(b, rb);
    ra[2] += STEPSIZE;
    rb[2] += STEPSIZE;
    tr = gi.trace(ra, (float *)mins, (float *)maxs, rb, NULL, MASK_PLAYERSOLID);
    if (tr.fraction == 1 && !tr.startsolid)
        return true;

    // under a ceiling a crouched player fits beneath, the raised box is
    // in it: try again within a crouched player's box, from a step above
    // the feet (origin - 24 + STEPSIZE) to its top (origin + 4)
    static const vec3_t cmins = { -8, -8, -6 }, cmaxs = { 8, 8, 4 };
    tr = gi.trace((float *)a, (float *)cmins, (float *)cmaxs, (float *)b, NULL, MASK_PLAYERSOLID);
    return tr.fraction == 1 && !tr.startsolid;
}

// a bot's whole width, from a step above its feet to its head (crouched:
// a crouched player's top), from node to node: where a bot walks a link
static qboolean dn_hull_line(const vec3_t a, const vec3_t b, qboolean crouch)
{
    static const vec3_t mins = { -16, -16, -24 + STEPSIZE };
    vec3_t maxs = { 16, 16, crouch ? 4 : 32 };
    trace_t tr = gi.trace((float *)a, (float *)mins, maxs, (float *)b, NULL, MASK_PLAYERSOLID);
    return tr.fraction == 1 && !tr.startsolid;
}

// the node this stand belongs to: the nearest one close enough and in
// sight, if any
static int dn_find(const vec3_t o)
{
    int cx, cy, cz, best = INVALID;
    float best_d = 1e9f;

    dn_cell(o, &cx, &cy, &cz);
    for (int dx = -1; dx <= 1; dx++)
        for (int dy = -1; dy <= 1; dy++)
            for (int dz = -1; dz <= 1; dz++) {
                for (int n = dn_cell_head[dn_hash(cx + dx, cy + dy, cz + dz)]; n != INVALID; n = dn_next[n]) {
                    float ddx = nodes[n].origin[0] - o[0], ddy = nodes[n].origin[1] - o[1];
                    float dzv = fabsf(nodes[n].origin[2] - o[2]);
                    float d = sqrtf(ddx * ddx + ddy * ddy);
                    if (d > DN_MERGE_XY || dzv > DN_MERGE_Z || d + dzv >= best_d)
                        continue;
                    if (!dn_clear_line(nodes[n].origin, o))
                        continue;
                    best = n;
                    best_d = d + dzv;
                }
            }
    return best;
}

static int dn_node(const vec3_t o, const vec3_t normal, byte type)
{
    int n = dn_find(o);

    if (n != INVALID)
        return n;
    n = BOTLIB_AddNode((float *)o, (float *)normal, type);
    if (n == INVALID)
        return INVALID;
    dn_hash_add(n);
    dn.nodes++;
    return n;
}

static qboolean dn_link(int from, int to, byte type)
{
    if (from == INVALID || to == INVALID || from == to)
        return false;
    for (int i = 0; i < nodes[from].num_links; i++)
        if (nodes[from].links[i].targetNode == to)
            return false;
    if (!BOTLIB_AddNodeLink(from, to, type, true))
        return false;
    dn.links++;
    return true;
}

/*
 * The bots' launched jump (BOTLIB_DoParabolaJump) replayed against the
 * map: aimed at 32 units over the target, as fast as that is far, 432 up
 * plus the height to make, under gravity. True when it comes down near
 * the target before hitting anything else.
 */
static qboolean dn_launch_reaches(const vec3_t from, const vec3_t to)
{
    vec3_t pos, vel, aim, next, dir;
    float g = sv_gravity ? sv_gravity->value : 800;
    const float dt = 0.025f;
    trace_t tr;

    VectorCopy(to, aim);
    aim[2] += 32;
    VectorSubtract(aim, from, dir);
    float speed = VectorLength(dir);
    if (speed < 1)
        return false;
    dir[2] = 0;
    VectorNormalize(dir);
    VectorScale(dir, speed, vel);
    vel[2] = 432 + (to[2] - from[2]);

    VectorCopy(from, pos);
    pos[2] += 1;
    for (float t = 0; t < 3.0f; t += dt) {
        VectorMA(pos, dt, vel, next);
        vel[2] -= g * dt;
        tr = gi.trace(pos, (float *)dn_mins, (float *)dn_maxs, next, NULL, MASK_PLAYERSOLID);
        if (tr.startsolid)
            return false;
        float dxy = sqrtf((tr.endpos[0] - to[0]) * (tr.endpos[0] - to[0]) +
                          (tr.endpos[1] - to[1]) * (tr.endpos[1] - to[1]));
        if (dxy < 40 && fabsf(tr.endpos[2] - to[2]) < 40)
            return true;            // there
        if (tr.fraction < 1) {
            // a floor near the target is a landing; anything else a wall
            if (tr.plane.normal[2] >= 0.7f && dxy < 64 && fabsf(tr.endpos[2] - to[2]) < 48)
                return true;
            if (tr.plane.normal[2] >= 0.7f && vel[2] < 0)
                return false;       // came down short or long
            // slide along a wall a little, as the player would
            VectorCopy(tr.endpos, pos);
            float into = DotProduct(vel, tr.plane.normal);
            VectorMA(vel, -into, tr.plane.normal, vel);
            continue;
        }
        VectorCopy(next, pos);
    }
    return false;
}

// Floor all the way between two stands: a walk can make it. Probed every
// 16 units down from a little above the higher end, as far as a fall the
// bots take standing.
static qboolean dn_floor_between(const vec3_t a, const vec3_t b)
{
    vec3_t d, p, down;
    trace_t tr;
    float len, top = max(a[2], b[2]);

    VectorSubtract(b, a, d);
    d[2] = 0;
    len = VectorNormalize(d);
    for (float s = 16; s < len - 8; s += 16) {
        VectorMA(a, s, d, p);
        p[2] = top;
        VectorCopy(p, down);
        down[2] -= 24 + NODE_MAX_FALL_HEIGHT;
        tr = gi.trace(p, NULL, NULL, down, NULL, MASK_PLAYERSOLID);
        if (tr.fraction == 1 || tr.startsolid)
            return false;
        // a drop deeper than a step under the lower end is a hole
        if (tr.endpos[2] < min(a[2], b[2]) - 24 - STEPSIZE * 2)
            return false;
    }
    return true;
}

typedef struct {
    vec3_t  o;
    vec3_t  normal;
    qboolean ground, crouch, ladder, water;
} dn_stand_t;

static void dn_classify(const mvp_sample_t *s, dn_stand_t *st)
{
    vec3_t below;
    trace_t tr;

    MvdPath_Origin(s, st->o);
    st->crouch = s->viewheight < 10;
    VectorCopy(st->o, below);
    below[2] -= 6;
    tr = gi.trace(st->o, (float *)dn_mins, (float *)(st->crouch ? dn_cmaxs : dn_maxs), below, NULL, MASK_PLAYERSOLID);
    st->ground = tr.fraction < 1 && tr.plane.normal[2] >= 0.7f && !tr.startsolid;
    if (st->ground)
        VectorCopy(tr.plane.normal, st->normal);
    else
        VectorSet(st->normal, 0, 0, 1);
    // a ladder the way the player movement finds one: a short step
    // against something whose contents say ladder (the solid leaf a
    // zero-length test lands in does not carry the flag)
    st->ladder = false;
    for (int d = 0; d < 4 && !st->ladder; d++) {
        vec3_t to;
        VectorCopy(st->o, to);
        to[d >> 1] += (d & 1) ? -2 : 2;
        tr = gi.trace(st->o, (float *)dn_mins, (float *)dn_maxs, to, NULL, MASK_PLAYERSOLID);
        st->ladder = tr.fraction < 1 && (tr.contents & CONTENTS_LADDER);
    }
    st->water = (gi.pointcontents(st->o) & MASK_WATER) != 0;
}

// The move from one node to the next, from what happened between them
/*
 * The players' jumps and ladder climbs, for the bots to make the way the
 * players do (botlib_moves.c) rather than with the bot library's launch:
 * every one made is a candidate for its pair of nodes; one made by at
 * least DN_MOVE_VOTES players, and which a bot's own jump - a run or a
 * hop at no more than nav_demos_jumpspeed, 270 up - replayed against the
 * map makes, is linked as a walk and listed in bots/nav/<map>.moves.
 */
#define DN_MOVE_VOTES   3
#define DN_MOVE_HASH    4096

static struct {
    vec3_t      takeoff, takeoff_vel;   // the last ground sample, and how fast he went over it
    qboolean    takeoff_ok;             // taken on the ground, not mid-air
    vec3_t      ao[3];                  // the last three samples in the air since the takeoff
    int         an;
    qboolean    kicked;                 // pressed again in the air: his upward speed rose
    vec3_t      kick;                   // ...at about this sample (the touch is within 0.1 s)
    int         lad_n;                  // ladder samples since the last node
    float       lad_xy[2], lad_dir[2], lad_zmin, lad_zmax;
} dn_mv;

typedef struct dn_cand_s {
    int         kind;                   // BOT_MOVE_JUMP, BOT_MOVE_LADDER_UP / _DOWN
    int         from, to, count;
    vec3_t      a, b;                   // sums: takeoff and landing, or pole and exit
    float       speed;                  // sum: the players' takeoff speeds
    float       dir[2];                 // ladder: the facing, summed
    float       z1, z2;                 // ladder: lowest and highest held on, summed
    vec3_t      kick;                   // jump: the second presses' spots, summed
    int         kn;                     // ...and how many
    struct dn_cand_s *next;
} dn_cand_t;

static dn_cand_t *dn_cand_head[DN_MOVE_HASH];
static int dn_moves_double, dn_moves_jump, dn_moves_ladder, dn_moves_jump_rejected, dn_moves_ladder_rejected, dn_moves_trusted;

static dn_cand_t *dn_cand(int kind, int from, int to)
{
    unsigned h = ((unsigned)from * 7919u + (unsigned)to * 31u + kind) % DN_MOVE_HASH;
    for (dn_cand_t *c = dn_cand_head[h]; c; c = c->next)
        if (c->kind == kind && c->from == from && c->to == to)
            return c;
    dn_cand_t *c = calloc(1, sizeof(*c));
    if (!c)
        return NULL;
    c->kind = kind;
    c->from = from;
    c->to = to;
    c->next = dn_cand_head[h];
    dn_cand_head[h] = c;
    return c;
}

static void dn_cands_free(void)
{
    for (int i = 0; i < DN_MOVE_HASH; i++) {
        while (dn_cand_head[i]) {
            dn_cand_t *n = dn_cand_head[i]->next;
            free(dn_cand_head[i]);
            dn_cand_head[i] = n;
        }
    }
}

// a move a player made between two nodes, noted as a candidate
static qboolean dn_note_move(int from, int to, const vec3_t start, const vec3_t end, qboolean air, qboolean ladder)
{
    float dz = end[2] - start[2];

    if (ladder && fabsf(dz) > NODE_MAX_JUMP_HEIGHT && dn_mv.lad_n >= 3) {
        dn_cand_t *c = dn_cand(dz > 0 ? BOT_MOVE_LADDER_UP : BOT_MOVE_LADDER_DOWN, from, to);
        if (c) {
            c->count++;
            c->a[0] += dn_mv.lad_xy[0] / dn_mv.lad_n;
            c->a[1] += dn_mv.lad_xy[1] / dn_mv.lad_n;
            c->dir[0] += dn_mv.lad_dir[0];
            c->dir[1] += dn_mv.lad_dir[1];
            c->z1 += dn_mv.lad_zmin;
            c->z2 += dn_mv.lad_zmax;
            VectorAdd(c->b, end, c->b);
        }
        return true;
    }
    if (air && !ladder && dn_mv.takeoff_ok && dz > -DN_DROP &&
        (dz > STEPSIZE || !dn_floor_between(start, end))) {
        dn_cand_t *c = dn_cand(BOT_MOVE_JUMP, from, to);
        if (c) {
            c->count++;
            VectorAdd(c->a, dn_mv.takeoff, c->a);
            VectorAdd(c->b, end, c->b);
            c->speed += sqrtf(dn_mv.takeoff_vel[0] * dn_mv.takeoff_vel[0] + dn_mv.takeoff_vel[1] * dn_mv.takeoff_vel[1]);
            if (dn_mv.kicked) {
                VectorAdd(c->kick, dn_mv.kick, c->kick);
                c->kn++;
            }
        }
    }
    return false;
}

// A bot's jump replayed: from the takeoff at `speed` toward the landing,
// 270 up, under gravity, a body the size of a player, gaining speed in
// the air by strafing as a player does: angled right, each 10 Hz frame's
// 30 u/s of air acceleration adds ~17000 to the speed squared (171000 a
// second; 300 to 450 in one jump), of which DN_STRAFE_GAIN is counted, for
// the curve and the aim. True if it comes down on the landing's floor
// near it before anything else stops it.
#define DN_STRAFE_GAIN  (0.7f * 171000)
static qboolean dn_jump_lands(const vec3_t takeoff, const vec3_t landing, float speed, qboolean twice, qboolean *used)
{
    qboolean again = twice;
    if (used)
        *used = false;
    vec3_t pos, vel, next, dir;
    float g = sv_gravity ? sv_gravity->value : 800;
    const float dt = 0.025f;

    VectorSubtract(landing, takeoff, dir);
    dir[2] = 0;
    if (VectorNormalize(dir) < 1)
        return false;
    VectorScale(dir, speed, vel);
    vel[2] = 270;
    VectorCopy(takeoff, pos);
    pos[2] += 1;
    for (float t = 0; t < 2.0f; t += dt) {
        VectorMA(pos, dt, vel, next);
        vel[2] -= g * dt;
        float h = sqrtf(vel[0] * vel[0] + vel[1] * vel[1]);
        if (h > 1 && h < 600) {
            float nh = sqrtf(h * h + DN_STRAFE_GAIN * dt);
            vel[0] *= nh / h;
            vel[1] *= nh / h;
        }
        trace_t tr = gi.trace(pos, (float *)dn_mins, (float *)dn_maxs, next, NULL, MASK_PLAYERSOLID);
        if (tr.startsolid)
            return false;
        if (tr.fraction < 1 && tr.plane.normal[2] < 0.7f && again) {
            // into an edge: the movement steps up onto it if its top is
            // within a step of the feet; ground there while rising under
            // 180 - and jump held - is a second jump, 270 on top: a
            // double jump, off a ledge about half a body high
            vec3_t up = { pos[0], pos[1], pos[2] + STEPSIZE }, upnext = { next[0], next[1], next[2] + STEPSIZE }, down;
            trace_t tu = gi.trace(up, (float *)dn_mins, (float *)dn_maxs, upnext, NULL, MASK_PLAYERSOLID);
            if (!tu.startsolid && tu.fraction == 1) {
                VectorSet(down, upnext[0], upnext[1], upnext[2] - STEPSIZE - 1);
                trace_t td = gi.trace(upnext, (float *)dn_mins, (float *)dn_maxs, down, NULL, MASK_PLAYERSOLID);
                if (td.fraction < 1 && td.plane.normal[2] >= 0.7f && vel[2] <= 180) {
                    VectorCopy(td.endpos, pos);
                    vel[2] = vel[2] + 270 < 270 ? 270 : vel[2] + 270;
                    again = false;
                    if (used)
                        *used = true;
                    continue;
                }
            }
        }
        if (tr.fraction < 1 && tr.plane.normal[2] >= 0.7f && again && vel[2] <= 180 &&
            !(sqrtf((tr.endpos[0] - landing[0]) * (tr.endpos[0] - landing[0]) + (tr.endpos[1] - landing[1]) * (tr.endpos[1] - landing[1])) < 48 &&
              fabsf(tr.endpos[2] - landing[2]) < 32)) {
            // down on a ledge on the way, still rising or about to fall: up again
            VectorCopy(tr.endpos, pos);
            pos[2] += 0.25f;
            vel[2] = vel[2] + 270 < 270 ? 270 : vel[2] + 270;
            again = false;
            if (used)
                *used = true;
            continue;
        }
        if (tr.fraction < 1) {
            float dxy = sqrtf((tr.endpos[0] - landing[0]) * (tr.endpos[0] - landing[0]) +
                              (tr.endpos[1] - landing[1]) * (tr.endpos[1] - landing[1]));
            if (tr.plane.normal[2] >= 0.7f)
                return vel[2] <= 0 && dxy < 48 && fabsf(tr.endpos[2] - landing[2]) < 32;
            return false;       // a wall on the way
        }
        VectorCopy(next, pos);
    }
    return false;
}

// the slowest run-up a 270 up jump lands from, or 0 if none under the
// cap; failing that, one with a double jump off a ledge on the way (*twice)
static float dn_jump_speed(const vec3_t takeoff, const vec3_t landing, float cap, qboolean *twice)
{
    float g = sv_gravity ? sv_gravity->value : 800;
    float dz = landing[2] - takeoff[2];
    float dxy = sqrtf((landing[0] - takeoff[0]) * (landing[0] - takeoff[0]) + (landing[1] - takeoff[1]) * (landing[1] - takeoff[1]));
    *twice = false;
    float disc = 270 * 270 - 2 * g * dz;
    if (disc >= 0) {
        float t = (270 + sqrtf(disc)) / g;
        // flat out it needs dxy / t; the strafing makes up some of it
        for (float v = max(dxy / t * 0.6f, 60.0f); v <= cap; v += 15)
            if (dn_jump_lands(takeoff, landing, v, false, NULL))
                return v;
    }
    // two jumps reach 270^2 + (270 + 180)^2 over 2g at the most: ~160 up
    if (dz > 160)
        return 0;
    for (float v = 60; v <= cap; v += 15) {
        qboolean used;
        if (dn_jump_lands(takeoff, landing, v, true, &used) && used) {
            *twice = true;
            return v;
        }
    }
    return 0;
}

// the candidates made often enough, checked, into links and the move list
static void dn_moves_finish(void)
{
    float cap = gi.cvar("nav_demos_jumpspeed", "300", 0)->value;   // a run; faster needs a hop chain lined up

    BOTLIB_MovesClear();
    dn_moves_double = dn_moves_jump = dn_moves_ladder = dn_moves_jump_rejected = dn_moves_ladder_rejected = dn_moves_trusted = 0;
    for (int h = 0; h < DN_MOVE_HASH; h++) {
        for (dn_cand_t *c = dn_cand_head[h]; c; c = c->next) {
            if (c->count < DN_MOVE_VOTES)
                continue;
            bot_move_t m;
            memset(&m, 0, sizeof(m));
            m.kind = c->kind;
            m.from = c->from;
            m.to = c->to;
            m.count = c->count;
            VectorScale(c->a, 1.0f / c->count, m.a);
            VectorScale(c->b, 1.0f / c->count, m.b);

            if (c->kind == BOT_MOVE_JUMP) {
                // the linker's walk does it already: nothing to add
                qboolean walked = false;
                for (int l = 0; l < nodes[c->from].num_links; l++)
                    if (nodes[c->from].links[l].targetNode == c->to)
                        walked = true;
                if (walked)
                    continue;
                qboolean twice;
                m.speed = dn_jump_speed(m.a, m.b, cap, &twice);
                // past the model - a double jump off a lip or crate edge it
                // finds no ledge for, a hop chain faster than a run: up to
                // 240 up and 450 across, the planned jump (a step-by-step
                // simulation of the player movement) decides in the game,
                // and one that keeps failing is unlinked for the map. The
                // model alone left out the players' roof climbs: 1168 jumps,
                // the most used 435 times (106 up over 91)
                if (!m.speed && gi.cvar("nav_demos_trustplayers", "1", 0)->value > 0) {
                    float dz = m.b[2] - m.a[2];
                    float dxy = sqrtf((m.b[0] - m.a[0]) * (m.b[0] - m.a[0]) + (m.b[1] - m.a[1]) * (m.b[1] - m.a[1]));
                    if (dz <= 240 && dxy <= 450) {
                        m.speed = min(cap, max(dxy * 1.2f, 200.0f));
                        twice = dz > 40;
                        dn_moves_trusted++;
                    }
                }
                if (!m.speed) {
                    if (getenv("DN_REJ"))   // REJ temporary
                        gi.dprintf("REJ %d %.0f %.0f %.0f  %.0f %.0f %.0f dxy %.0f dz %.0f\n", c->count, m.a[0], m.a[1], m.a[2], m.b[0], m.b[1], m.b[2],
                            sqrtf((m.b[0] - m.a[0]) * (m.b[0] - m.a[0]) + (m.b[1] - m.a[1]) * (m.b[1] - m.a[1])), m.b[2] - m.a[2]);
                    dn_moves_jump_rejected++;
                    continue;
                }
                m.z2 = twice;       // a double jump: the bot holds jump through the rise
                if (c->kn >= 2 && c->kn * 3 >= c->count) {
                    VectorScale(c->kick, 1.0f / c->kn, m.kick);
                    m.kick_frac = (float)c->kn / c->count;
                }
                dn_moves_jump++;
                dn_moves_double += twice;
            } else {
                m.a[2] = c->z1 / c->count;
                m.z2 = c->z2 / c->count;
                m.yaw = RAD2DEG(atan2f(c->dir[1], c->dir[0]));
                if (c->dir[0] * c->dir[0] + c->dir[1] * c->dir[1] < 0.25f * c->count * c->count) {
                    dn_moves_ladder_rejected++;     // they faced every which way: not a climb
                    continue;
                }
                dn_moves_ladder++;
            }
            dn_link(c->from, c->to, NODE_MOVE);
            BOTLIB_MovesAdd(&m);
        }
    }
    dn_cands_free();
}

static void dn_segment(int from, int to, const vec3_t start, const vec3_t end,
                       qboolean air, float peak, qboolean crouch, qboolean ladder, qboolean water)
{
    float rise = peak - start[2];
    float dz = end[2] - start[2];

    if (dn_note_move(from, to, start, end, air, ladder))
        return;                 // a ladder climb: botlib_moves.c makes it
    if (ladder && fabsf(dz) > NODE_MAX_JUMP_HEIGHT) {
        // "nav_demos_ladder 0": none (the bots cannot climb a pole)
        if (!gi.cvar("nav_demos_ladder", "0", 0)->value)
            return;
        // the convention of the bot library's own ladders: the bottom
        // node is LADDER_DOWN, the top LADDER_UP, and the links so
        int bottom = dz > 0 ? from : to, top = dz > 0 ? to : from;
        nodes[bottom].type = NODE_LADDER_DOWN;
        nodes[top].type = NODE_LADDER_UP;
        dn_link(bottom, top, NODE_LADDER_DOWN);
        dn_link(top, bottom, NODE_LADDER_UP);
        dn.ladder++;
        return;
    }
    // A move a player made, which the bots' own reachability test
    // (the one their autogen links with) must also pass: the bot library
    // judges and types the link, so a bot gets only moves it can carry
    // out. Off with "nav_demos_dc 0", to type them from the demo alone.
    if (gi.cvar("nav_demos_dc", "1", 0)->value) {
        int r = DC_Reachability(from, to, nodes[from].origin, nodes[to].origin, nodes[from].normal);
        if (r == INVALID || (r == NODE_JUMPPAD && !gi.cvar("nav_demos_launch", "0", 0)->value)) {
            dn.dc_rejected++;
            return;
        }
        if (dn_link_mode == 2) {
            // the linker walks; from the demo only what it cannot see:
            // short drops, and short jumps up a box's height
            vec3_t d;
            VectorSubtract(nodes[to].origin, nodes[from].origin, d);
            float xy = sqrtf(d[0] * d[0] + d[1] * d[1]);
            qboolean drop = r == NODE_STAND_DROP || r == NODE_CROUCH_DROP || r == NODE_UNSAFE_DROP;
            qboolean jump = r == NODE_JUMPPAD || r == NODE_JUMP;
            if (xy > DN_SHORT_XY || !(drop || (jump && d[2] <= NODE_MAX_JUMP_HEIGHT))) {
                dn.dc_rejected++;
                return;
            }
        }
        if (dn_link(from, to, r)) {
            switch (r) {
            case NODE_MOVE: case NODE_STEP: dn.walk++; break;
            case NODE_CROUCH: dn.crouch++; break;
            case NODE_JUMP: dn.jump++; break;
            case NODE_JUMPPAD: dn.longjump++; break;
            case NODE_STAND_DROP: case NODE_CROUCH_DROP: case NODE_UNSAFE_DROP: dn.drop++; break;
            case NODE_LADDER: case NODE_LADDER_UP: case NODE_LADDER_DOWN: dn.ladder++; break;
            }
        }
        // a walk goes both ways, where the bots' test says so
        if (r == NODE_MOVE || r == NODE_STEP || r == NODE_CROUCH) {
            int back = DC_Reachability(to, from, nodes[to].origin, nodes[from].origin, nodes[to].normal);
            if (back == NODE_MOVE || back == NODE_STEP || back == NODE_CROUCH)
                dn_link(to, from, back);
        }
        return;
    }

    if (water) {
        if (dn_link(from, to, NODE_WATER))
            dn.water++;
        dn_link(to, from, NODE_WATER);
        return;
    }
    // What the move needs, not how the player made it: players hop while
    // they run, so being in the air says little. Up more than one jump
    // reaches is a double jump; a hole on the way, a long jump: both the
    // bots' launch, where it makes it.
    qboolean gap = !dn_floor_between(start, end);
    if (dz > NODE_MAX_JUMP_HEIGHT || (gap && dz > -DN_DROP)) {
        if (!gi.cvar("nav_demos_launch", "0", 0)->value ||
            !dn_launch_reaches(nodes[from].origin, nodes[to].origin)) {
            dn.launch_rejected++;
            return;
        }
        if (dn_link(from, to, NODE_JUMPPAD)) {
            if (dz > NODE_MAX_JUMP_HEIGHT)
                dn.highjump++;
            else
                dn.longjump++;
        }
        return;
    }
    if (dz < -DN_DROP) {
        byte type = -dz > NODE_MAX_CROUCH_FALL_HEIGHT ? NODE_UNSAFE_DROP :
                    crouch || -dz > NODE_MAX_FALL_HEIGHT ? NODE_CROUCH_DROP : NODE_STAND_DROP;
        if (dn_link(from, to, type))
            dn.drop++;
        return;
    }
    // up more than a step, or something on the way jumped over: a jump
    if (dz > STEPSIZE || (air && rise > DN_JUMP_RISE && !dn_clear_line(nodes[from].origin, nodes[to].origin))) {
        if (dn_link(from, to, NODE_JUMP))
            dn.jump++;
        return;
    }
    // walked: both ways, where a bot can walk it
    if (!dn_hull_line(nodes[from].origin, nodes[to].origin, crouch)) {
        dn.walk_rejected++;
        return;
    }
    if (dn_link(from, to, crouch ? NODE_CROUCH : NODE_MOVE)) {
        if (crouch)
            dn.crouch++;
        else
            dn.walk++;
    }
    dn_link(to, from, crouch ? NODE_CROUCH : NODE_MOVE);
}

static void dn_trail(const mvp_demo_t *demo, const mvp_trail_t *t)
{
    int cur = INVALID;
    vec3_t start = { 0 }, last = { 0 };
    float peak = 0;
    qboolean air = false, crouch = false, ladder = false, water = false;
    vec3_t prev = { 0 };

    memset(&dn_mv, 0, sizeof(dn_mv));
    for (int i = 0; i < t->count; i++) {
        dn_stand_t st;
        const mvp_sample_t *sample = &demo->samples[t->first + i];
        dn_classify(sample, &st);
        dn.samples++;

        if (i && Distance(st.o, last) > DN_TELEPORT) {
            cur = INVALID;      // respawned or teleported: no move between
            air = crouch = ladder = water = false;
            memset(&dn_mv, 0, sizeof(dn_mv));
        }
        VectorCopy(last, prev);
        VectorCopy(st.o, last);

        // on a ladder, off the ground: a climb, one link from the foot to
        // where he steps off (the bot library's ladders are two nodes,
        // the bottom one LADDER_DOWN, the top one LADDER_UP)
        if (st.ladder && !st.ground && !st.water) {
            // where he held on, and which way he faced
            float yaw = DEG2RAD(sample->yaw * (360.0f / 65536));
            if (!dn_mv.lad_n || st.o[2] < dn_mv.lad_zmin)
                dn_mv.lad_zmin = st.o[2];
            if (!dn_mv.lad_n || st.o[2] > dn_mv.lad_zmax)
                dn_mv.lad_zmax = st.o[2];
            dn_mv.lad_xy[0] += st.o[0];
            dn_mv.lad_xy[1] += st.o[1];
            dn_mv.lad_dir[0] += cosf(yaw);
            dn_mv.lad_dir[1] += sinf(yaw);
            dn_mv.lad_n++;
            ladder = true;
            continue;
        }
        if (!st.ground && !st.ladder && !st.water) {
            // in the air: how high above the takeoff it gets
            if (cur != INVALID && st.o[2] > peak)
                peak = st.o[2];
            // a second jump in the air: three air samples whose height
            // curves up where gravity curves it down 8 a frame at 10 Hz
            // (the ground sample before them is left out: a takeoff part
            // way into the frame curves up the same)
            VectorCopy(dn_mv.ao[1], dn_mv.ao[0]);
            VectorCopy(dn_mv.ao[2], dn_mv.ao[1]);
            VectorCopy(st.o, dn_mv.ao[2]);
            if (++dn_mv.an >= 3 && !dn_mv.kicked &&
                dn_mv.ao[2][2] - 2 * dn_mv.ao[1][2] + dn_mv.ao[0][2] > 4) {
                dn_mv.kicked = true;
                VectorCopy(dn_mv.ao[1], dn_mv.kick);
            }
            air = true;
            crouch |= st.crouch;
            continue;
        }

        byte type = st.water ? NODE_WATER :
                    st.crouch ? NODE_CROUCH : NODE_MOVE;
        int n = dn_node(st.o, st.normal, type);
        if (n == INVALID) {
            cur = INVALID;
            continue;
        }
        crouch |= st.crouch;
        water |= st.water;
        if (n != cur) {
            if (cur != INVALID && dn_link_mode != 1)
                dn_segment(cur, n, start, st.o, air, peak, crouch, ladder, water);
            cur = n;
            VectorCopy(st.o, start);
            peak = st.o[2];
            air = ladder = water = false;
            dn_mv.lad_n = 0;
            dn_mv.lad_xy[0] = dn_mv.lad_xy[1] = 0;
            dn_mv.lad_dir[0] = dn_mv.lad_dir[1] = 0;
            crouch = st.crouch;
        }
        // the last ground under him before he leaves it: a takeoff
        VectorCopy(st.o, dn_mv.takeoff);
        VectorSubtract(st.o, prev, dn_mv.takeoff_vel);
        VectorScale(dn_mv.takeoff_vel, 10, dn_mv.takeoff_vel);
        dn_mv.takeoff_ok = i > 0 && !st.water;
        dn_mv.an = 0;
        dn_mv.kicked = false;
    }
}

static const char *dn_gamedir(void)
{
    cvar_t *game = gi.cvar("game", "action", 0);
    return game->string[0] ? game->string : "action";
}

// demos/ under the game: basedir/game/demos, else game/demos from here
static void dn_demodir(char *out, size_t size)
{
    cvar_t *basedir = gi.cvar("basedir", ".", 0);
    struct stat st;

    Q_snprintf(out, size, "%s/%s/demos", basedir->string, dn_gamedir());
    if (stat(out, &st) == 0)
        return;
    Q_snprintf(out, size, "%s/demos", dn_gamedir());
}

typedef struct {
    char    name[MAX_OSPATH];
    time_t  mtime;
} dn_file_t;

static int dn_cmp(const void *a, const void *b)
{
    const dn_file_t *fa = a, *fb = b;
    return fa->mtime < fb->mtime ? 1 : fa->mtime > fb->mtime ? -1 : 0;
}

// a demo of this map: the map's name in the file's, between separators
static qboolean dn_demo_of_map(const char *file, const char *map)
{
    size_t len = strlen(file), ml = strlen(map);

    if (len < 5 || Q_stricmp(file + len - 5, ".mvd2"))
        return false;
    for (const char *p = file; (p = Q_stristr(p, map)) != NULL; p++) {
        char before = p == file ? '_' : p[-1], after = p[ml];
        if ((before == '_' || before == '-') && (after == '_' || after == '-' || after == '.'))
            return true;
    }
    return false;
}

static mvp_demo_t *dn_load(const char *path)
{
    FILE *f = fopen(path, "rb");
    byte *data;
    long len;
    char err[128];
    mvp_demo_t *demo;

    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len <= 0 || !(data = malloc(len))) {
        fclose(f);
        return NULL;
    }
    if (fread(data, 1, len, f) != (size_t)len) {
        free(data);
        fclose(f);
        return NULL;
    }
    fclose(f);
    demo = MvdPath_Parse(data, len, err, sizeof(err));
    free(data);
    if (!demo)
        gi.cprintf(NULL, PRINT_HIGH, "nav_demos: %s: %s\n", path, err);
    return demo;
}

// The folders BOTLIB_SaveNavCompressed writes into (./game/bots/nav):
// an install may have no bots/ at all
void BOTLIB_NavDemosMakeDirs(void)
{
    char path[MAX_OSPATH];
    cvar_t *botdir = gi.cvar("botdir", "bots", 0);

    Q_snprintf(path, sizeof(path), "./%s/%s", dn_gamedir(), botdir->string);
    dn_mkdir(path);
    Q_strlcat(path, "/nav", sizeof(path));
    dn_mkdir(path);
}

// the map's demos in demos/, newest first, at most max_demos: how many
static int dn_list_demos(dn_file_t *files, int cap, int max_demos, char *dir, size_t dirsize)
{
    char path[MAX_OSPATH * 2];
    int nfiles = 0;
    DIR *d;
    struct dirent *e;

    dn_demodir(dir, dirsize);
    if (!(d = opendir(dir))) {
        gi.cprintf(NULL, PRINT_HIGH, "nav_demos: no %s\n", dir);
        return 0;
    }
    while ((e = readdir(d)) != NULL && nfiles < cap) {
        struct stat st;
        if (!dn_demo_of_map(e->d_name, level.mapname))
            continue;
        Q_snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
        if (stat(path, &st) != 0)
            continue;
        Q_strlcpy(files[nfiles].name, e->d_name, sizeof(files[nfiles].name));
        files[nfiles].mtime = st.st_mtime;
        nfiles++;
    }
    closedir(d);
    if (!nfiles) {
        gi.cprintf(NULL, PRINT_HIGH, "nav_demos: no .mvd2 of %s in %s\n", level.mapname, dir);
        return 0;
    }
    qsort(files, nfiles, sizeof(files[0]), dn_cmp);     // newest first
    if (max_demos <= 0 || max_demos > DN_MAX_DEMOS)
        max_demos = DN_MAX_DEMOS;
    return nfiles > max_demos ? max_demos : nfiles;
}

void BOTLIB_NavFromDemos(int max_demos)
{
    char dir[MAX_OSPATH], path[MAX_OSPATH * 2];
    static dn_file_t files[DN_MAX_DEMOS * 8];
    int nfiles = dn_list_demos(files, q_countof(files), max_demos, dir, sizeof(dir));

    if (!nfiles)
        return;

    // a new navigation, from the demos alone
    BOTLIB_FreeNodes();
    BOTLIB_InitNodes();
    BOTLIB_FreeAreaNodes();
    memset(&dn, 0, sizeof(dn));
    for (int i = 0; i < DN_HASH; i++)
        dn_cell_head[i] = INVALID;

    dn_cands_free();
    dn_link_mode = (int)gi.cvar("nav_demos_link", "2", 0)->value;
    for (int i = 0; i < nfiles; i++) {
        Q_snprintf(path, sizeof(path), "%s/%s", dir, files[i].name);
        mvp_demo_t *demo = dn_load(path);
        if (!demo)
            continue;
        if (Q_stricmp(demo->map, level.mapname)) {
            gi.cprintf(NULL, PRINT_HIGH, "nav_demos: %s is of %s, skipped\n", files[i].name, demo->map);
            MvdPath_Free(demo);
            continue;
        }
        dn.demos++;
        for (int t = 0; t < demo->trail_count; t++) {
            dn_trail(demo, &demo->trails[t]);
            dn.trails++;
        }
        MvdPath_Free(demo);
    }

    if (dn_link_mode) {
        BOTLIB_LinkAllNodesTogether(NULL);
        dn_moves_finish();
        dn.links = 0;
        for (int i = 0; i < numnodes; i++)
            dn.links += nodes[i].num_links;
    }

    gi.cprintf(NULL, PRINT_HIGH,
        "nav_demos: %d demos, %d trails, %d frames -> %d nodes, %d links\n"
        "  walk %d, crouch %d, drop %d, jump %d, long jump %d, double jump %d, ladder %d, water %d\n"
        "  left out: %d launches that would not make it, %d walks through walls, %d the bots' reachability test refused\n"
        "  the players' own moves, for the bots: %d jumps (%d of them double jumps, %d past the model kept for the planner, %d out of reach), %d ladders (%d not)\n"
        "  'sv nav_save' to keep it; the map's next load uses it\n",
        dn.demos, dn.trails, dn.samples, dn.nodes, dn.links,
        dn.walk, dn.crouch, dn.drop, dn.jump, dn.longjump, dn.highjump, dn.ladder, dn.water,
        dn.launch_rejected, dn.walk_rejected, dn.dc_rejected,
        dn_moves_jump, dn_moves_double, dn_moves_trusted, dn_moves_jump_rejected, dn_moves_ladder, dn_moves_ladder_rejected);
}

/*
 * The players' opening routes: "sv nav_routes [count]"
 *
 * Where each player went from his spawn at LIGHTS until he first fired,
 * killed, or ROUTE_SECONDS after ACTION!, as the points he touched the
 * ground at. Routes from the same spawn that run the same way are folded
 * into one, counted; the file bots/nav/<map>.routes keeps positions, not
 * node numbers, so it outlives a rebuilt .nav. botlib_routes.c has the
 * bots take one at round start.
 */
#define RT_SECONDS      8       // after ACTION!: the opening run
#define RT_POINTS       64      // most ground points kept per route
#define RT_SPACING      64      // between two kept points
#define RT_MIN_LEN      400     // shorter: he held his spawn
#define RT_SAME_START   64
#define RT_SAME_PATH    160     // every check point of two routes within this: the same route
#define RT_CHECKS       8
#define RT_MAX          16384

typedef struct {
    int     count;
    int     npoints;
    int     delay_sum;          // frames from LIGHTS until he left the spawn, summed over the runs folded in
    float   len;
    vec3_t  points[RT_POINTS];
    vec3_t  checks[RT_CHECKS];  // the route at even steps of its length
} dn_route_t;

static dn_route_t *rt_routes;
static int rt_count;

static void rt_resample(dn_route_t *r)
{
    float step = r->len / (RT_CHECKS - 1), at = 0, next = 0;
    int c = 0;

    for (int i = 1; i < r->npoints && c < RT_CHECKS; i++) {
        float seg = Distance(r->points[i - 1], r->points[i]);
        while (c < RT_CHECKS && next <= at + seg) {
            float f = seg > 0 ? (next - at) / seg : 0;
            LerpVector(r->points[i - 1], r->points[i], f, r->checks[c]);
            c++;
            next = step * c;
        }
        at += seg;
    }
    while (c < RT_CHECKS) {
        VectorCopy(r->points[r->npoints - 1], r->checks[c]);
        c++;
    }
}

static void rt_add(const dn_route_t *r)
{
    for (int i = 0; i < rt_count; i++) {
        dn_route_t *o = &rt_routes[i];
        if (Distance(o->points[0], r->points[0]) > RT_SAME_START)
            continue;
        if (r->len > o->len * 1.4f || o->len > r->len * 1.4f)
            continue;
        int c;
        for (c = 0; c < RT_CHECKS; c++)
            if (Distance(o->checks[c], r->checks[c]) > RT_SAME_PATH)
                break;
        if (c == RT_CHECKS) {
            o->count++;
            o->delay_sum += r->delay_sum;
            return;
        }
    }
    if (rt_count < RT_MAX)
        rt_routes[rt_count++] = *r;
}

static int rt_trail(const mvp_demo_t *demo, const mvp_trail_t *t)
{
    int end = MVP_ACTION_FRAMES + RT_SECONDS * 10;
    dn_route_t r;
    vec3_t last;

    if (end > t->count)
        end = t->count;
    if (t->kill_count && t->kills[0] < end)
        end = t->kills[0];
    for (int i = MVP_ACTION_FRAMES; i < end; i++)
        if (demo->samples[t->first + i].flags & MVP_SHOT) {
            end = i;
            break;
        }

    memset(&r, 0, sizeof(r));
    r.count = 1;
    MvdPath_Origin(&demo->samples[t->first], r.points[0]);
    r.delay_sum = end;
    for (int i = 1; i < end; i++) {
        vec3_t o;
        MvdPath_Origin(&demo->samples[t->first + i], o);
        if (Distance(o, r.points[0]) > 32) {
            r.delay_sum = i - 1;
            break;
        }
    }
    r.npoints = 1;
    VectorCopy(r.points[0], last);
    for (int i = 1; i < end && r.npoints < RT_POINTS; i++) {
        dn_stand_t st;
        dn_classify(&demo->samples[t->first + i], &st);
        if (Distance(st.o, last) > DN_TELEPORT)
            break;              // a teleporter, or a respawn
        VectorCopy(st.o, last);
        if (!st.ground || st.ladder || st.water)
            continue;
        if (Distance(st.o, r.points[r.npoints - 1]) < RT_SPACING)
            continue;
        r.len += Distance(st.o, r.points[r.npoints - 1]);
        VectorCopy(st.o, r.points[r.npoints]);     // a macro: no ++ in its arguments
        r.npoints++;
    }
    if (r.len < RT_MIN_LEN || r.npoints < 3)
        return 0;
    rt_resample(&r);
    rt_add(&r);
    return 1;
}

/*
 * The players' openings themselves, frame by frame: where each one was,
 * where he looked, on the ground or not, crouched or not, every tenth of
 * a second from LIGHTS until the same end as a route's. botlib_opening.c
 * has a bot that spawned on the same spot play one back. Newest demos
 * first, OP_PER_SPAWN at most from one spawn spot.
 */
#define OP_PER_SPAWN    400
#define OP_MAX          4096
#define OP_MIN_GONE     300     // he got at least this far from the spawn

enum { OP_GROUND = 1, OP_CROUCH = 2 };

typedef struct {
    short   o[3];
    short   yaw, pitch;         // tenths of a degree
    byte    flags;
} op_frame_t;

typedef struct {
    int         n;
    op_frame_t  *f;
    byte        wc;             // his weapon class (dn_wclass)
    byte        has_es;
    short       es[3];          // where the enemy spawned that round (dn_enemy_spawn)
} op_run_t;

static op_run_t *op_runs;
static int op_count;

/*
 * The weapon a player carried in a round, as a class: snipers, M4 and MP5
 * players and shotgun and hand cannon players run very different ways.
 * The primary he held most frames of the trail; failing any, the pistols'
 * and knives' class. 0: nothing held. botlib_opening.c has the same
 * classes for a bot's weapon.
 */
enum { WC_NONE, WC_SNIPER, WC_RIFLE, WC_CLOSE, WC_LIGHT, WC_COUNT };

static int dn_wclass_of(int w)
{
    switch (w) {
    case 6: return WC_SNIPER;           // as the vwep numbers them: the items' typeNum
    case 2: case 3: return WC_RIFLE;    // MP5, M4
    case 4: case 5: return WC_CLOSE;    // M3, hand cannon
    case 1: case 7: case 8: return WC_LIGHT;    // MK23, dual, knife
    }
    return WC_NONE;
}

static int dn_wclass(const mvp_demo_t *demo, const mvp_trail_t *t)
{
    int held[256] = { 0 };
    for (int i = 0; i < t->count; i++)
        held[demo->samples[t->first + i].weapon]++;
    int best = 0, bw = 0;
    for (int w = 1; w < 256; w++) {
        int c = dn_wclass_of(w);
        if (c == WC_NONE || c == WC_LIGHT)
            continue;
        if (held[w] > best) {
            best = held[w];
            bw = w;
        }
    }
    if (best)
        return dn_wclass_of(bw);
    for (int w = 1; w < 256; w++)
        if (dn_wclass_of(w) == WC_LIGHT && held[w] > best) {
            best = held[w];
            bw = w;
        }
    return dn_wclass_of(bw);
}

/*
 * Where the other team spawned in his round: a team spawns on one spot,
 * so the LIGHTS sample most of the enemy's trails share. The way the
 * enemy comes in decides where a player looks and goes; botlib_opening.c
 * prefers the pieces recorded with the enemy where its own is.
 */
static qboolean dn_enemy_spawn(const mvp_demo_t *demo, const mvp_trail_t *t, short es[3])
{
    const mvp_round_t *rd = &demo->rounds[t->round];
    int best = -1, best_n = 0;
    for (int a = 0; a < rd->trail_count; a++) {
        const mvp_trail_t *ta = &demo->trails[rd->trail_first + a];
        if (ta->team == t->team || !ta->count)
            continue;
        vec3_t oa;
        MvdPath_Origin(&demo->samples[ta->first], oa);
        int n = 0;
        for (int b = 0; b < rd->trail_count; b++) {
            const mvp_trail_t *tb = &demo->trails[rd->trail_first + b];
            if (tb->team == t->team || !tb->count)
                continue;
            vec3_t ob;
            MvdPath_Origin(&demo->samples[tb->first], ob);
            if (Distance(oa, ob) < 96)
                n++;
        }
        if (n > best_n) {
            best_n = n;
            best = a;
        }
    }
    if (best < 0)
        return false;
    vec3_t o;
    MvdPath_Origin(&demo->samples[demo->trails[rd->trail_first + best].first], o);
    for (int k = 0; k < 3; k++)
        es[k] = (short)Q_rint(o[k]);
    return true;
}

static int op_trail(const mvp_demo_t *demo, const mvp_trail_t *t)
{
    int end = MVP_ACTION_FRAMES + RT_SECONDS * 10;
    vec3_t start, last;
    float gone = 0;

    if (op_count >= OP_MAX)
        return 0;
    if (end > t->count)
        end = t->count;
    if (t->kill_count && t->kills[0] < end)
        end = t->kills[0];
    /*
     * Not cut at his first shot ("nav_op_shot" 1: as before). Players fire
     * at once - of 17959 openings in 64 demos the first shot is a median
     * 1.1 s after ACTION!, 47% of them inside a second (an M4 down the
     * street, running) - and run on: so cut, an opening was a median 254
     * units of ground after ACTION!, and whole to 8 s or his death 1435.
     * The bots had the players' speed for two seconds (median 266 u/s to
     * their 250) and then 194 to their 251-261, handed to the bot
     * library's paths (a median 121 u/s there, a third of it stood) with
     * the route not run. A bot lets go of it for a man in sight as before.
     */
    if (gi.cvar("nav_op_shot", "0", 0)->value > 0)
        for (int i = MVP_ACTION_FRAMES; i < end; i++)
            if (demo->samples[t->first + i].flags & MVP_SHOT) {
                end = i;
                break;
            }
    if (end < MVP_ACTION_FRAMES)
        return 0;

    MvdPath_Origin(&demo->samples[t->first], start);
    int same = 0;
    for (int i = 0; i < op_count; i++) {
        const op_frame_t *f0 = &op_runs[i].f[0];
        if (fabsf(f0->o[0] - start[0]) < 16 && fabsf(f0->o[1] - start[1]) < 16 && fabsf(f0->o[2] - start[2]) < 24)
            same++;
    }
    if (same >= OP_PER_SPAWN)
        return 0;

    op_frame_t *f = malloc(sizeof(*f) * end);
    if (!f)
        return 0;
    VectorCopy(start, last);
    int n = 0;
    for (int i = 0; i < end; i++) {
        const mvp_sample_t *sm = &demo->samples[t->first + i];
        dn_stand_t st;
        dn_classify(sm, &st);
        if (Distance(st.o, last) > DN_TELEPORT)
            break;
        VectorCopy(st.o, last);
        for (int k = 0; k < 3; k++)
            f[n].o[k] = (short)Q_rint(st.o[k]);
        f[n].yaw = (short)Q_rint(SHORT2ANGLE(sm->yaw) * 10);
        float pitch = SHORT2ANGLE(sm->pitch);
        if (pitch > 180)
            pitch -= 360;
        f[n].pitch = (short)Q_rint(pitch * 10);
        f[n].flags = (st.ground ? OP_GROUND : 0) | (st.crouch ? OP_CROUCH : 0);
        float d = Distance(st.o, start);
        if (d > gone)
            gone = d;
        n++;
    }
    if (gone < OP_MIN_GONE || n < MVP_ACTION_FRAMES) {
        free(f);
        return 0;
    }
    op_runs[op_count].n = n;
    op_runs[op_count].f = f;
    op_runs[op_count].wc = dn_wclass(demo, t);
    op_runs[op_count].has_es = dn_enemy_spawn(demo, t, op_runs[op_count].es);
    op_count++;
    return 1;
}

static void op_write(int demos)
{
    char path[MAX_OSPATH * 2];
    cvar_t *botdir = gi.cvar("botdir", "bots", 0);
    FILE *f;

    Q_snprintf(path, sizeof(path), "./%s/%s/nav/%s.openings", dn_gamedir(), botdir->string, level.mapname);
    if (!(f = fopen(path, "w"))) {
        gi.cprintf(NULL, PRINT_HIGH, "nav_routes: cannot write %s\n", path);
        return;
    }
    fprintf(f, "// %s: the players' openings from %d demos, a tenth of a second a frame from LIGHTS - w and the weapon class (1 sniper, 2 M4/MP5, 3 M3/HC, 4 pistols/knife), frames, then x y z yaw pitch flags (1 ground, 2 crouched) each, then e and where the enemy spawned that round\n", level.mapname, demos);
    int per[WC_COUNT] = { 0 };
    for (int i = 0; i < op_count; i++) {
        per[op_runs[i].wc]++;
        fprintf(f, "w%d %d", op_runs[i].wc, op_runs[i].n);
        for (int k = 0; k < op_runs[i].n; k++) {
            const op_frame_t *o = &op_runs[i].f[k];
            fprintf(f, " %d %d %d %d %d %d", o->o[0], o->o[1], o->o[2], o->yaw, o->pitch, o->flags);
        }
        if (op_runs[i].has_es)      // at the end: an older reader stops at the frames
            fprintf(f, " e %d %d %d", op_runs[i].es[0], op_runs[i].es[1], op_runs[i].es[2]);
        fprintf(f, "\n");
        free(op_runs[i].f);
    }
    fclose(f);
    gi.cprintf(NULL, PRINT_HIGH, "nav_routes: %d openings played back 1:1 (none %d sniper %d rifle %d close %d light %d), in %s\n",
        op_count, per[0], per[1], per[2], per[3], per[4], path);
    op_count = 0;
}

/*
 * The players' movement everywhere, in pieces: FL_FRAMES (3 s) of it from
 * every FL_EVERY-th frame of every round after ACTION!, kept FL_PER_CELL
 * to a FL_CELL cell of where it starts (a fair draw over all the demos).
 * No piece with a shot in it or just before: that is a fight, the bot
 * library's. bots/nav/<map>.flows, binary; botlib_opening.c plays them
 * back one after another wherever a bot is.
 */
#define FL_FRAMES       30
#define FL_EVERY        5
#define FL_CELL         96
#define FL_PER_CELL     32
#define FL_HASH         65536

typedef struct {
    int         key;            // the cell, -1 free
    int         wc;             // and the weapon class: each its own draw
    int         seen;           // pieces that started in it
    int         count;
    op_frame_t  *f[FL_PER_CELL];
    short       es[FL_PER_CELL][3];     // where the enemy spawned that round, as op_run_t's
} fl_cell_t;

static fl_cell_t *fl_cells;

static int fl_key(const vec3_t o)
{
    int x = (int)floorf(o[0] / FL_CELL) & 1023, y = (int)floorf(o[1] / FL_CELL) & 1023, z = (int)floorf(o[2] / FL_CELL) & 1023;
    return (x << 20) | (y << 10) | z;
}

static fl_cell_t *fl_cell(int key, int wc)
{
    unsigned h = ((unsigned)key * 2654435761u + (unsigned)wc * 40503u) & (FL_HASH - 1);
    for (int i = 0; i < FL_HASH; i++, h = (h + 1) & (FL_HASH - 1)) {
        if (fl_cells[h].key == key && fl_cells[h].wc == wc)
            return &fl_cells[h];
        if (fl_cells[h].key == -1) {
            fl_cells[h].key = key;
            fl_cells[h].wc = wc;
            return &fl_cells[h];
        }
    }
    return NULL;
}

static void fl_trail(const mvp_demo_t *demo, const mvp_trail_t *t)
{
    int wc = dn_wclass(demo, t);
    short es[3] = { 0, 0, 0 };
    if (!dn_enemy_spawn(demo, t, es))
        es[0] = es[1] = es[2] = -32768;     // unknown
    for (int s0 = MVP_ACTION_FRAMES + 20; s0 + FL_FRAMES < t->count; s0 += FL_EVERY) {
        qboolean ok = true;
        for (int i = s0 - 10; i < s0 + FL_FRAMES && ok; i++)
            if (demo->samples[t->first + i].flags & MVP_SHOT)
                ok = false;
        for (int k = 0; k < t->kill_count && ok; k++)
            if (t->kills[k] >= s0 - 10 && t->kills[k] < s0 + FL_FRAMES)
                ok = false;
        if (!ok)
            continue;

        op_frame_t f[FL_FRAMES];
        vec3_t last;
        MvdPath_Origin(&demo->samples[t->first + s0], last);
        for (int i = 0; i < FL_FRAMES && ok; i++) {
            const mvp_sample_t *sm = &demo->samples[t->first + s0 + i];
            dn_stand_t st;
            dn_classify(sm, &st);
            if (Distance(st.o, last) > DN_TELEPORT || st.ladder || st.water)
                ok = false;     // the jumps and ladders are botlib_moves.c's
            VectorCopy(st.o, last);
            for (int k = 0; k < 3; k++)
                f[i].o[k] = (short)Q_rint(st.o[k]);
            f[i].yaw = (short)Q_rint(SHORT2ANGLE(sm->yaw) * 10);
            float pitch = SHORT2ANGLE(sm->pitch);
            if (pitch > 180)
                pitch -= 360;
            f[i].pitch = (short)Q_rint(pitch * 10);
            f[i].flags = (st.ground ? OP_GROUND : 0) | (st.crouch ? OP_CROUCH : 0);
        }
        if (!ok)
            continue;       // (a piece may start in the air: a hop chain goes on through it)

        vec3_t o = { f[0].o[0], f[0].o[1], f[0].o[2] };
        fl_cell_t *c = fl_cell(fl_key(o), wc);
        if (!c)
            continue;
        c->seen++;
        int slot = c->count < FL_PER_CELL ? c->count++ : rand() % c->seen;
        if (slot >= FL_PER_CELL)
            continue;       // a fair draw: every piece the same chance
        if (!c->f[slot] && !(c->f[slot] = malloc(sizeof(f))))
            continue;
        memcpy(c->f[slot], f, sizeof(f));
        memcpy(c->es[slot], es, sizeof(es));
    }
}

static void fl_write(void)
{
    char path[MAX_OSPATH * 2];
    cvar_t *botdir = gi.cvar("botdir", "bots", 0);
    int n = 0, cells = 0, per[WC_COUNT] = { 0 };

    Q_snprintf(path, sizeof(path), "./%s/%s/nav/%s.flows", dn_gamedir(), botdir->string, level.mapname);
    FILE *f = fopen(path, "wb");
    if (!f) {
        gi.cprintf(NULL, PRINT_HIGH, "nav_routes: cannot write %s\n", path);
        return;
    }
    for (int i = 0; i < FL_HASH; i++)
        if (fl_cells[i].key != -1)
            n += fl_cells[i].count;
    int head[3] = { 0x33574c46, n, FL_FRAMES };     // "FLW3": a weapon class byte and the enemy's spawn (3 shorts, -32768 unknown) before each piece
    fwrite(head, sizeof(head), 1, f);
    for (int i = 0; i < FL_HASH; i++) {
        fl_cell_t *c = &fl_cells[i];
        if (c->key == -1)
            continue;
        cells++;
        per[c->wc] += c->count;
        for (int k = 0; k < c->count; k++) {
            byte wc = c->wc;
            fwrite(&wc, 1, 1, f);
            fwrite(c->es[k], sizeof(c->es[k]), 1, f);
            for (int j = 0; j < FL_FRAMES; j++) {
                const op_frame_t *o = &c->f[k][j];
                short v[5] = { o->o[0], o->o[1], o->o[2], o->yaw, o->pitch };
                fwrite(v, sizeof(v), 1, f);
                fwrite(&o->flags, 1, 1, f);
            }
            free(c->f[k]);
        }
    }
    fclose(f);
    free(fl_cells);
    fl_cells = NULL;
    gi.cprintf(NULL, PRINT_HIGH, "nav_routes: %d pieces of the players' movement in %d places and weapons (none %d sniper %d rifle %d close %d light %d), in %s\n",
        n, cells, per[0], per[1], per[2], per[3], per[4], path);
}

/*
 * The players' movement in fights: FG_FRAMES (3 s) from just before a
 * shot, every FG_GAP frames while the shooting goes on. Kept relative to
 * where he aimed - each frame's velocity forward along the aim, to its
 * right and up, crouched or not, on the ground or not - so that a bot
 * plays it against its own aim, anywhere. Filed by the weapon he held
 * (the vwep index, the same on our server) and by how far off his target
 * was (the nearest enemy within FG_AIM of his aim). bots/nav/<map>.fights.
 */
#define FG_FRAMES       30
#define FG_LEAD         3       // frames before the shot it starts
#define FG_GAP          15
#define FG_AIM          25      // degrees
#define FG_MAX          100000

typedef struct {
    byte    weapon, range;
    short   v[FG_FRAMES][3];    // forward, right, up: u/s
    byte    flags[FG_FRAMES];
} fg_piece_t;

static fg_piece_t *fg_pieces;
static int fg_count;

static int fg_range(float d)
{
    return d < 300 ? 0 : d < 800 ? 1 : 2;
}

static void fg_trail(const mvp_demo_t *demo, const mvp_trail_t *t)
{
    const mvp_round_t *rd = &demo->rounds[t->round];
    int last = -1000;

    for (int i = FG_LEAD + 1; i + FG_FRAMES - FG_LEAD + 1 < t->count && fg_count < FG_MAX; i++) {
        const mvp_sample_t *sm = &demo->samples[t->first + i];
        if (!(sm->flags & MVP_SHOT) || i - last < FG_GAP || !sm->weapon)
            continue;
        last = i;
        int s0 = i - FG_LEAD;

        // his target: the nearest enemy near his aim, else the nearest
        vec3_t me, aim;
        MvdPath_Origin(sm, me);
        float yaw = SHORT2ANGLE(sm->yaw);
        VectorSet(aim, cosf(DEG2RAD(yaw)), sinf(DEG2RAD(yaw)), 0);
        float best_aim = 1e9f, best_any = 1e9f;
        for (int o = 0; o < rd->trail_count; o++) {
            const mvp_trail_t *ot = &demo->trails[rd->trail_first + o];
            if (ot == t || ot->team == t->team || i >= ot->count)
                continue;
            vec3_t him, d;
            MvdPath_Origin(&demo->samples[ot->first + i], him);
            VectorSubtract(him, me, d);
            float dist = VectorLength(d);
            d[2] = 0;
            VectorNormalize(d);
            if (DotProduct(d, aim) >= cosf(DEG2RAD(FG_AIM)) && dist < best_aim)
                best_aim = dist;
            if (dist < best_any)
                best_any = dist;
        }
        float dist = best_aim < 1e8f ? best_aim : best_any;
        if (dist > 1e8f)
            continue;

        fg_piece_t *pc = &fg_pieces[fg_count];
        pc->weapon = sm->weapon;
        pc->range = fg_range(dist);
        qboolean ok = true;
        for (int k = 0; k < FG_FRAMES && ok; k++) {
            const mvp_sample_t *a = &demo->samples[t->first + s0 + k], *b = &demo->samples[t->first + s0 + k + 1];
            vec3_t pa, pb, v;
            MvdPath_Origin(a, pa);
            MvdPath_Origin(b, pb);
            VectorSubtract(pb, pa, v);
            VectorScale(v, 10, v);
            if (VectorLength(v) > 1200) {
                ok = false;     // a teleport, a respawn
                break;
            }
            float ay = DEG2RAD(SHORT2ANGLE(a->yaw));
            float fx = cosf(ay), fy = sinf(ay);
            pc->v[k][0] = (short)Q_rint(v[0] * fx + v[1] * fy);
            pc->v[k][1] = (short)Q_rint(v[0] * fy - v[1] * fx);
            pc->v[k][2] = (short)Q_rint(v[2]);
            dn_stand_t st;
            dn_classify(a, &st);
            if (st.ladder || st.water)
                ok = false;
            pc->flags[k] = (st.ground ? OP_GROUND : 0) | (st.crouch ? OP_CROUCH : 0) | ((a->flags & MVP_SHOT) ? 4 : 0);
        }
        if (ok)
            fg_count++;
    }
}

static void fg_write(void)
{
    char path[MAX_OSPATH * 2];
    cvar_t *botdir = gi.cvar("botdir", "bots", 0);
    int per[256] = { 0 };

    Q_snprintf(path, sizeof(path), "./%s/%s/nav/%s.fights", dn_gamedir(), botdir->string, level.mapname);
    FILE *f = fopen(path, "wb");
    if (!f) {
        gi.cprintf(NULL, PRINT_HIGH, "nav_routes: cannot write %s\n", path);
        return;
    }
    int head[3] = { 0x31544746, fg_count, FG_FRAMES };      // "FGT1"
    fwrite(head, sizeof(head), 1, f);
    for (int i = 0; i < fg_count; i++) {
        fg_piece_t *pc = &fg_pieces[i];
        fwrite(&pc->weapon, 1, 1, f);
        fwrite(&pc->range, 1, 1, f);
        fwrite(pc->v, sizeof(pc->v), 1, f);
        fwrite(pc->flags, sizeof(pc->flags), 1, f);
        per[pc->weapon]++;
    }
    fclose(f);
    char list[256] = "";
    for (int w = 0; w < 256; w++)
        if (per[w])
            Q_strlcat(list, va(" w%d:%d", w, per[w]), sizeof(list));
    gi.cprintf(NULL, PRINT_HIGH, "nav_routes: %d pieces of the players' fighting (by weapon:%s), in %s\n", fg_count, list, path);
    fg_count = 0;
}

void BOTLIB_RoutesFromDemos(int max_demos)
{
    char dir[MAX_OSPATH], path[MAX_OSPATH * 2];
    static dn_file_t files[DN_MAX_DEMOS * 8];
    int nfiles = dn_list_demos(files, q_countof(files), max_demos, dir, sizeof(dir));
    int demos = 0, trails = 0, kept = 0, written = 0;
    cvar_t *botdir = gi.cvar("botdir", "bots", 0);
    FILE *f;

    if (!nfiles)
        return;
    if (!rt_routes && !(rt_routes = malloc(sizeof(*rt_routes) * RT_MAX)))
        return;
    rt_count = 0;
    op_count = 0;
    if (!(fl_cells = malloc(sizeof(*fl_cells) * FL_HASH)))
        return;
    if (!fg_pieces && !(fg_pieces = malloc(sizeof(*fg_pieces) * FG_MAX)))
        return;
    fg_count = 0;
    for (int i = 0; i < FL_HASH; i++) {
        fl_cells[i].key = -1;
        fl_cells[i].seen = fl_cells[i].count = 0;
        memset(fl_cells[i].f, 0, sizeof(fl_cells[i].f));
    }
    if (!op_runs && !(op_runs = malloc(sizeof(*op_runs) * OP_MAX)))
        return;
    for (int i = 0; i < nfiles; i++) {
        Q_snprintf(path, sizeof(path), "%s/%s", dir, files[i].name);
        mvp_demo_t *demo = dn_load(path);
        if (!demo)
            continue;
        if (Q_stricmp(demo->map, level.mapname)) {
            MvdPath_Free(demo);
            continue;
        }
        demos++;
        for (int t = 0; t < demo->trail_count; t++, trails++) {
            kept += rt_trail(demo, &demo->trails[t]);
            op_trail(demo, &demo->trails[t]);
            fl_trail(demo, &demo->trails[t]);
            fg_trail(demo, &demo->trails[t]);
        }
        MvdPath_Free(demo);
    }

    BOTLIB_NavDemosMakeDirs();
    Q_snprintf(path, sizeof(path), "./%s/%s/nav/%s.routes", dn_gamedir(), botdir->string, level.mapname);
    if (!(f = fopen(path, "w"))) {
        gi.cprintf(NULL, PRINT_HIGH, "nav_routes: cannot write %s\n", path);
        return;
    }
    fprintf(f, "// %s: the players' opening routes from %d demos - runs, points, frames from LIGHTS to leaving the spawn (mean), then x y z each\n", level.mapname, demos);
    for (int i = 0; i < rt_count; i++) {
        const dn_route_t *r = &rt_routes[i];
        if (r->count < 2)
            continue;           // one player once: not a route anybody runs
        fprintf(f, "%d %d %d", r->count, r->npoints, (r->delay_sum + r->count / 2) / r->count);
        for (int p = 0; p < r->npoints; p++)
            fprintf(f, " %.0f %.0f %.0f", r->points[p][0], r->points[p][1], r->points[p][2]);
        fprintf(f, "\n");
        written++;
    }
    fclose(f);
    gi.cprintf(NULL, PRINT_HIGH, "nav_routes: %d demos, %d trails, %d opening routes -> %d kinds, %d run more than once, in %s\n",
        demos, trails, kept, rt_count, written, path);
    op_write(demos);
    fl_write();
    fg_write();
}
