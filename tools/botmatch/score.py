"""How much the bots move like the players, from demos alone.

score.py [--ref <stock dump>,...] <bot dump>...
(sdump output: trail frame x y z pitch yaw viewheight weapon shot)

Every measure is a histogram over samples from ACTION! on, and two
histograms compare by their overlap (sum of the smaller share in each
bin: 1 the same, 0 nothing in common). The bots' overlap with the
players is divided by what players get against players: the player
demos split in two by demo, the smaller side cut to the bots' number
of samples, so both sides of the ratio carry the same sampling noise.
Match per measure: where the bots' overlap with the players lies between
stock botlib's (the upstream bots, --ref: 0%) and players' with each
other (100%). MATCH is the mean over the measures, each held to 0..100%.
"""
import collections
import math
import random
import sys

import os
S = os.environ.get("S", "/home/antti/q2pro-bots-scratch")


def load(path, tag=""):
    trails = collections.defaultdict(list)
    for line in open(path):
        p = line.split()
        if len(p) < 10:
            continue
        trails[tag + p[0]].append((int(p[1]), float(p[2]), float(p[3]), float(p[4]), float(p[5]), float(p[6]),
                                   int(p[7]), int(p[8]), int(p[9])))
    return trails


def angd(a, b):
    d = (a - b) % 360
    return d if d <= 180 else 360 - d


MEASURES = ["place", "place by time", "round pace", "jump height", "speed", "speed by place", "vertical", "stops", "turn", "pitch",
            "look by place", "look by place+way", "move vs look", "path bend", "crouch", "fight feet", "fight crouch", "fight turn"]
# per place: the measure within each place the bots were in, weighted by
# their share of it - how they move and look where they are, whatever
# they make of the map ("place" is that)
BY_PLACE = {"speed by place", "look by place", "look by place+way"}


def features(trails):
    """per measure: a list of (bin, weight)"""
    out = {m: collections.Counter() for m in MEASURES}
    n = 0
    for fr in trails.values():
        fr.sort()
        shots = [f[0] for f in fr if f[8]]
        si = 0
        still = 0
        prev_head = None
        for i in range(1, len(fr)):
            a, b = fr[i - 1], fr[i]
            if b[0] != a[0] + 1:
                prev_head = None
                continue
            vx, vy, vz = (b[1] - a[1]) * 10, (b[2] - a[2]) * 10, (b[3] - a[3]) * 10
            sp = math.hypot(vx, vy)
            if sp > 1200 or abs(vz) > 2000:
                prev_head = None
                continue        # a teleport, a respawn
            n += 1
            k = b[0]
            while si < len(shots) and shots[si] < k - 10:
                si += 1
            fight = si < len(shots) and abs(shots[si] - k) <= 10
            crouch = b[6] < 10
            out["place"][(int(b[1] // 96), int(b[2] // 96), int(b[3] // 64))] += 1
            age = k - 41
            tb = 0 if age < 50 else 1 if age < 150 else 2 if age < 300 else 3
            out["place by time"][(tb, int(b[1] // 192), int(b[2] // 192), int(b[3] // 96))] += 1
            out["round pace"][min(age // 50, 12)] += 1
            out["speed"][min(int(sp // 25), 24)] += 1
            cell = (int(b[1] // 96), int(b[2] // 96), int(b[3] // 64))
            out["speed by place"][(cell, min(int(sp // 75), 8))] += 1
            # where they look from a place: the yaw in 16ths, and with the
            # way they are moving through it (8 headings, or stood)
            yb = int((b[5] % 360) / 22.5 + 0.5) & 15
            out["look by place"][(cell, yb)] += 1
            way = 8 if sp < 50 else int(math.floor(math.atan2(vy, vx) / (math.pi / 4) + 8.5)) & 7
            out["look by place+way"][((cell, way), yb)] += 1
            out["vertical"][max(-8, min(8, int(round(vz / 100))))] += 1
            turn = angd(b[5], a[5])
            out["turn"][min(int(turn // 3), 30)] += 1
            out["pitch"][max(-9, min(9, int(b[4] // 5)))] += 1
            out["crouch"][crouch] += 1
            head = math.degrees(math.atan2(vy, vx)) if sp > 100 else None
            if head is not None:
                out["move vs look"][int(angd(head, b[5]) // 15)] += 1
                if prev_head is not None:
                    out["path bend"][min(int(angd(head, prev_head) // 3), 30)] += 1
            prev_head = head
            if sp < 50:
                still += 1
            elif still:
                out["stops"][min(int(math.log2(still)), 7)] += still
                still = 0
            if fight:
                rel = int(angd(head, b[5]) // 30) if head is not None else -1
                out["fight feet"][(min(int(sp // 50), 8), rel)] += 1
                out["fight crouch"][crouch] += 1
                out["fight turn"][min(int(turn // 3), 30)] += 1
        if still:
            out["stops"][min(int(math.log2(still)), 7)] += still
        # each rise: from where z starts going up to its top (jumps, double
        # jumps off a ledge, stairs), in 10-unit bins
        i = 1
        while i < len(fr) - 1:
            a, b = fr[i - 1], fr[i]
            if b[0] == a[0] + 1 and b[3] - a[3] > 8 and abs(b[1] - a[1]) < 120 and abs(b[2] - a[2]) < 120:
                z0, apex, j = a[3], b[3], i
                while j + 1 < len(fr) and fr[j + 1][0] == fr[j][0] + 1 and fr[j + 1][3] >= fr[j][3] - 0.5 and abs(fr[j + 1][1] - fr[j][1]) < 120:
                    j += 1
                    apex = max(apex, fr[j][3])
                out["jump height"][min(int((apex - z0) // 10), 15)] += 1
                i = j + 1
            else:
                i += 1
    return out, n


def overlap_by_place(a, b):
    ta = sum(a.values())
    ga, gb = collections.defaultdict(collections.Counter), collections.defaultdict(collections.Counter)
    for (w, k), v in a.items():
        ga[w][k] += v
    for (w, k), v in b.items():
        gb[w][k] += v
    return sum(sum(aw.values()) / ta * overlap_plain(aw, gb[w]) for w, aw in ga.items() if w in gb) if ta else 0.0


def overlap(a, b):
    if a and isinstance(next(iter(a)), tuple) and len(next(iter(a))) == 4:
        # place by time: the place within each time window, weighted by the
        # players' share of it (the shares themselves are "round pace")
        ta = sum(a.values())
        tot = 0.0
        for w in {k[0] for k in a}:
            aw = collections.Counter({k: v for k, v in a.items() if k[0] == w})
            bw = collections.Counter({k: v for k, v in b.items() if k[0] == w})
            tot += sum(aw.values()) / ta * overlap_plain(aw, bw)
        return tot
    return overlap_plain(a, b)


def overlap_plain(a, b):
    ta, tb = sum(a.values()), sum(b.values())
    if not ta or not tb:
        return 0.0
    return sum(min(a[k] / ta, b[k] / tb) for k in a.keys() & b.keys())


def ov(m, a, b):
    return overlap_by_place(a, b) if m in BY_PLACE else overlap(a, b)


def subsample(trails, n_samples, rng):
    keys = list(trails)
    rng.shuffle(keys)
    out, got = {}, 0
    for k in keys:
        if got >= n_samples:
            break
        out[k] = trails[k]
        got += len(trails[k])
    return out


def main():
    rng = random.Random(1)
    players = load(f"{S}/players.txt")
    args = sys.argv[1:]
    ref = None
    if args and args[0] == "--ref":
        ref = {}
        for i, path in enumerate(args[1].split(",")):
            ref.update(load(path, f"r{i}:"))
        args = args[2:]
    bots = {}
    for i, path in enumerate(args):
        bots.update(load(path, f"{i}:"))
    rf = features(subsample(ref, sum(len(v) for v in bots.values()), rng))[0] if ref else None
    bf, bn = features(bots)
    pf, pn = features(players)

    # players against players: demos split in two (a trail id per demo is not
    # kept, so split by trail blocks of a demo's size, ~300), the one side cut
    # to the bots' sample count - several draws, averaged
    ids = sorted(players, key=int)
    base = collections.defaultdict(list)
    for draw in range(4):
        blocks = [ids[i:i + 300] for i in range(0, len(ids), 300)]
        rng.shuffle(blocks)
        half_a = {k: players[k] for b in blocks[:len(blocks) // 2] for k in b}
        half_b = {k: players[k] for b in blocks[len(blocks) // 2:] for k in b}
        cut = subsample(half_a, bn, rng)
        cf, _ = features(cut)
        hf, _ = features(half_b)
        for m in MEASURES:
            base[m].append(ov(m, cf[m], hf[m]))

    print(f"bots {bn} samples, players {pn}")
    print(f"{'':14} {'stock':>6} {'bots':>6} {'players':>8} {'match':>6}")
    total = []
    for m in MEASURES:
        b = ov(m, bf[m], pf[m])
        bb = sum(base[m]) / len(base[m])
        if rf is not None:
            st = ov(m, rf[m], pf[m])
            r = max(0.0, min(1.0, (b - st) / (bb - st))) if bb > st else 1.0
            sts = f"{st:6.2f}"
        else:
            # without a reference: the players' gap over the bots'
            r = min(1.0, (1 - bb) / (1 - b)) if b < 1 else 1.0
            sts = f"{'':6}"
        total.append(r)
        print(f"{m:18} {sts} {b:6.2f} {bb:8.2f} {100 * r:5.0f}%")
    print(f"{'MATCH':14} {'':6} {'':8} {100 * sum(total) / len(total):5.0f}%")
    fb = sum(bf["fight crouch"].values()) / max(bn, 1)
    fp = sum(pf["fight crouch"].values()) / max(pn, 1)
    print(f"within a second of a shot: bots {100 * fb:.0f}% of the time, players {100 * fp:.0f}%")


if __name__ == "__main__":
    main()
