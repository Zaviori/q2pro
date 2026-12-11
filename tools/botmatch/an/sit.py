import sys, collections, math, statistics
# Game situations in the players' rounds: alive counts per team frame by
# frame (a trail ends at its death). Rows: id k x y z pitch yaw vh weapon shot demo round team
src = sys.argv[1]
rounds = collections.defaultdict(lambda: collections.defaultdict(dict))
for l in open(src):
    f = l.split()
    if len(f) < 13: continue
    rounds[(f[10], f[11])][int(f[1])][f[0]] = (float(f[2]), float(f[3]), float(f[4]), f[12])
def angle_at(t, a, b):
    ax, ay = a[0] - t[0], a[1] - t[1]; bx, by = b[0] - t[0], b[1] - t[1]
    na, nb = math.hypot(ax, ay), math.hypot(bx, by)
    if na < 1 or nb < 1: return None
    return math.degrees(math.acos(max(-1, min(1, (ax*bx + ay*by) / (na*nb)))))
ang = collections.defaultdict(list)          # situation -> surround angles
ang_t = collections.defaultdict(list)        # Nv1: (seconds into it, angle)
dist_t = collections.defaultdict(list)       # Nv1: (seconds into it, mean attacker distance)
occ_all = collections.Counter(); occ_adv = collections.Counter(); adv_rounds = collections.defaultdict(set)
dest = collections.Counter(); dest_rounds = collections.defaultdict(set)
n_sit = collections.Counter(); sit_rounds = collections.Counter()
for key, frames in rounds.items():
    ks = sorted(frames)
    start = {}      # (team, situation) -> frame it began
    seen_sit = set()
    for k in ks:
        rows = frames[k]
        teams = collections.defaultdict(list)
        for pid, (x, y, z, t) in rows.items(): teams[t].append((pid, (x, y, z)))
        if len(teams) != 2: continue
        (ta, A), (tb, B) = sorted(teams.items())
        for own, mine, theirs in ((ta, A, B), (tb, B, A)):
            no, ne = len(mine), len(theirs)
            sit = f"{no}v{ne}"
            n_sit[sit] += 1
            if sit not in seen_sit: seen_sit.add(sit)
            for pid, p in mine:
                cell = (int(p[0]) // 128, int(p[1]) // 128, int(p[2]) // 96)
                occ_all[cell] += 1
                if no > ne:
                    occ_adv[cell] += 1; adv_rounds[cell].add(key)
            # surround: the angle at each enemy between its two nearest attackers
            if no >= 2:
                for _, e in theirs:
                    near = sorted(mine, key=lambda q: math.dist(q[1], e))[:2]
                    if math.dist(near[1][1], e) > 1500: continue
                    a = angle_at(e, near[0][1], near[1][1])
                    if a is not None: ang[sit if no <= 3 and ne <= 3 else ('ahead' if no > ne else 'even/behind')].append(a)
            if no >= 2 and ne == 1:
                sk = (own, 'Nv1')
                if sk not in start: start[sk] = k
                s = (k - start[sk]) / 10
                e = theirs[0][1]
                near = sorted(mine, key=lambda q: math.dist(q[1], e))[:2]
                a = angle_at(e, near[0][1], near[1][1])
                if a is not None: ang_t[int(min(s, 20) // 4)].append(a)
                dist_t[int(min(s, 20) // 4)].append(statistics.mean(math.dist(q[1], e) for q in mine))
                if k - start[sk] == 50:     # where they are 5 s into it
                    for pid, p in mine:
                        c = (int(p[0]) // 256, int(p[1]) // 256, int(p[2]) // 96)
                        dest[c] += 1; dest_rounds[c].add(key)
    for s in seen_sit: sit_rounds[s] += 1
print("frames by situation (own v enemy):", ", ".join(f"{s} {100*n/sum(n_sit.values()):.0f}%" for s, n in n_sit.most_common(10)))
print("rounds reaching 2v1 or 3v1:", sum(1 for k in rounds if 1), "rounds total;", sit_rounds['2v1'], "with 2v1,", sit_rounds['3v1'], "with 3v1")
print("surround angle at the enemy between his two nearest attackers (within 1500): median, share over 90 deg")
for s in ('2v2', '3v3', '3v2', '2v1', '3v1', 'ahead', 'even/behind'):
    v = ang.get(s, [])
    if v: print(f"   {s:12s} n {len(v):7d}  median {statistics.median(v):5.0f}  over 90: {100*sum(x > 90 for x in v)/len(v):3.0f}%  over 135: {100*sum(x > 135 for x in v)/len(v):3.0f}%")
print("Nv1 over its course (s into it): surround angle median / attackers' mean distance to him")
for b in sorted(ang_t):
    print(f"   {b*4:2d}-{b*4+4:2d} s: angle {statistics.median(ang_t[b]):4.0f} (over 90: {100*sum(x > 90 for x in ang_t[b])/len(ang_t[b]):3.0f}%), distance {statistics.median(dist_t[b]):5.0f}  n {len(ang_t[b])}")
print("where the ahead team is 5 s into Nv1 (256-cells), the most common, with the rounds they come from:")
for c, n in dest.most_common(8):
    print(f"   cell x {c[0]*256}..{c[0]*256+256} y {c[1]*256}..{c[1]*256+256} z {c[2]*96}: {n} players, {len(dest_rounds[c])} rounds")
print("cells most over-visited when ahead (lift = share ahead / share overall, 30+ rounds):")
tot_all, tot_adv = sum(occ_all.values()), sum(occ_adv.values())
lift = [((occ_adv[c]/tot_adv) / (occ_all[c]/tot_all), c) for c in occ_adv if len(adv_rounds[c]) >= 30 and occ_all[c] > 500]
for lf, c in sorted(lift, reverse=True)[:8]:
    print(f"   cell x {c[0]*128} y {c[1]*128} z {c[2]*96}: lift {lf:.2f}, {len(adv_rounds[c])} rounds")
