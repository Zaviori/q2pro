import sys, collections, math, statistics
# M4/MP5 bursts (shots with gaps of 2 frames or less) by the distance to the
# enemy aimed at (the nearest within 12 degrees of the view), and what came
# after a burst: the pause to the next one, and the share that moved 96+
# units within 1.5 s (off the line: to cover)
bands = [(0, 500), (500, 1000), (1000, 1500), (1500, 9999)]
for src in sys.argv[1:]:
    rounds = collections.defaultdict(lambda: collections.defaultdict(dict))
    for l in open(src):
        f = l.split()
        if len(f) < 13: continue
        rounds[(f[10], f[11])][int(f[1])][f[0]] = (float(f[2]), float(f[3]), float(f[4]), float(f[5]), float(f[6]), int(f[8]), int(f[9]), f[12])
    stat = {b: {'len': [], 'pause': [], 'moved': 0, 'n': 0} for b in bands}
    for key, frames in rounds.items():
        cur = {}   # pid -> [start, last, dists, x, y]
        done = []
        for k in sorted(frames):
            rows = frames[k]
            for pid, (x, y, z, p, yaw, w, shot, team) in rows.items():
                if not shot or w not in (2, 3): continue
                # the aimed-at enemy
                fx, fy, fz = math.cos(math.radians(yaw)) * math.cos(math.radians(p)), math.sin(math.radians(yaw)) * math.cos(math.radians(p)), -math.sin(math.radians(p))
                best = None
                for q, r in rows.items():
                    if r[7] == team: continue
                    dx, dy, dz = r[0] - x, r[1] - y, r[2] - z
                    d = math.sqrt(dx*dx + dy*dy + dz*dz)
                    if d < 1: continue
                    if (dx*fx + dy*fy + dz*fz) / d >= math.cos(math.radians(12)) and (best is None or d < best): best = d
                if best is None: continue
                c = cur.get(pid)
                if c and k - c[1] <= 2:
                    c[1] = k; c[2].append(best)
                else:
                    if c: done.append((pid,) + tuple(c))
                    cur[pid] = [k, k, [best], x, y]
        for pid, c in cur.items(): done.append((pid,) + tuple(c))
        done.sort(key=lambda b: b[1])
        bypid = collections.defaultdict(list)
        for b in done: bypid[b[0]].append(b)
        for pid, bs in bypid.items():
            for i, (_, s, e, ds, x, y) in enumerate(bs):
                d = statistics.median(ds)
                band = next(b for b in bands if b[0] <= d < b[1])
                st = stat[band]; st['n'] += 1; st['len'].append(len(ds))
                if i + 1 < len(bs) and bs[i+1][1] - e < 100: st['pause'].append((bs[i+1][1] - e) / 10)
                # moved after the burst
                p0 = frames.get(e, {}).get(pid)
                for j in range(e + 1, e + 16):
                    pj = frames.get(j, {}).get(pid)
                    if p0 and pj and math.hypot(pj[0] - p0[0], pj[1] - p0[1]) >= 96:
                        st['moved'] += 1; break
    print(src.split('/')[-1])
    for b in bands:
        st = stat[b]
        if not st['n']: continue
        print(f"   {b[0]:4d}-{b[1] if b[1] < 9999 else '':5}: bursts {st['n']:6d}, shots per burst median {statistics.median(st['len']):.0f} (90th {sorted(st['len'])[int(0.9*len(st['len']))]}), "
              f"pause to the next {statistics.median(st['pause']) if st['pause'] else 0:.1f} s, moved 96+ within 1.5 s {100*st['moved']/st['n']:.0f}%")
