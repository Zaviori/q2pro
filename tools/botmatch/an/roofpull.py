import sys, collections, math, statistics
# How players (and bots) act on the roofs, by the roof nodes the map check
# found (ROOFNODE lines: n x y z clearance-to-edge).
# trail rows: id k x y z pitch yaw vh weapon shot demo round team
roof = collections.defaultdict(list)
for l in open(sys.argv[1]):
    if l.startswith('ROOFNODE'):
        _, n, x, y, z, c = l.split()
        roof[(int(float(x)) // 64, int(float(y)) // 64)].append((float(x), float(y), float(z), float(c)))
big = set()
allr = [r for v in roof.values() for r in v]
for rx, ry, rz, c in allr:
    if any(c2 >= 96 and abs(rz2 - rz) < 32 and math.hypot(rx2 - rx, ry2 - ry) < 160 for rx2, ry2, rz2, c2 in allr):
        big.add((rx, ry, rz))
for k in list(roof):
    roof[k] = [r for r in roof[k] if (r[0], r[1], r[2]) in big]
print('big-roof nodes', len(big), 'of', len(allr))
def on_roof(x, y, z):
    best = None
    cx, cy = int(x) // 64, int(y) // 64
    for i in (-1, 0, 1):
        for j in (-1, 0, 1):
            for rx, ry, rz, c in roof.get((cx + i, cy + j), ()):
                d = math.hypot(rx - x, ry - y)
                if d <= 64 and abs(rz - z) < 40 and (best is None or d < best[0]):
                    best = (d, c)
    return best[1] if best else None
for src in sys.argv[2:]:
    rounds = collections.defaultdict(lambda: collections.defaultdict(dict))
    for l in open(src):
        f = l.split()
        if len(f) < 13: continue
        rounds[(f[10], f[11])][int(f[1])][f[0]] = (float(f[2]), float(f[3]), float(f[4]), int(f[9]), f[12])
    # per player track on roofs: clearance by frame, shots by frame
    edge_shots = pulled = 0; pull_t = []
    arrivals = arr_shot = arr_shot_before = 0
    for key, frames in rounds.items():
        tracks = collections.defaultdict(dict)
        for k, rows in frames.items():
            for pid, (x, y, z, shot, team) in rows.items():
                c = on_roof(x, y, z)
                tracks[pid][k] = (c, shot)
        for pid, t in tracks.items():
            ks = sorted(t)
            last_shot_edge = -999
            prev = None
            for k in ks:
                c, shot = t[k]
                # 1. a shot near the edge, not another in the 1 s before: pulled back to the middle (>= 96) within 2 s?
                if shot and c is not None and c <= 48 and k - last_shot_edge > 10:
                    edge_shots += 1
                    for j in range(k + 1, k + 21):
                        if j in t and t[j][0] is not None and t[j][0] >= 96:
                            pulled += 1; pull_t.append(j - k); break
                if shot and c is not None and c <= 48:
                    last_shot_edge = k
                # 2. arrivals at the edge (from >= 96 to <= 40): a shot within 2 s after? within 2 s before (tracking)?
                if prev is not None and c is not None and prev >= 96 and c <= 40:
                    arrivals += 1
                    if any(j in t and t[j][1] for j in range(k, k + 21)): arr_shot += 1
                    if any(j in t and t[j][1] for j in range(k - 20, k)): arr_shot_before += 1
                if c is not None: prev = c
                elif k - 1 not in t or t.get(k - 1, (None,))[0] is None: prev = None
    print(f"{src.split('/')[-1]}: shots fired at a roof's edge {edge_shots}: back to the middle within 2 s {100*pulled/max(edge_shots,1):.0f}% (median {statistics.median(pull_t)/10 if pull_t else 0:.1f} s)")
    print(f"   trips from the middle to the edge {arrivals}: a shot within 2 s after {100*arr_shot/max(arrivals,1):.0f}%, a shot in the 2 s before {100*arr_shot_before/max(arrivals,1):.0f}%")
