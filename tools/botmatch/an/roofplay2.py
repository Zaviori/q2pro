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
    tot = up = still = 0; cs_still = []; cs_move = []; spells = []
    cond_frames = collections.Counter(); cond_peeks = collections.Counter(); cstill = collections.Counter(); cclr = collections.defaultdict(list)
    for key, frames in rounds.items():
        spell = collections.Counter(); prevc = {}; last_shot = {}
        for k in sorted(frames):
            rows = frames[k]
            for pid, (x, y, z, shot, team) in rows.items():
                if shot: last_shot[pid] = (k, x, y, z, team)
            for pid, (x, y, z, shot, team) in rows.items():
                tot += 1
                c = on_roof(x, y, z)
                if c is None:
                    if spell[pid] >= 10: spells.append(spell[pid])
                    spell[pid] = 0; prevc.pop(pid, None); continue
                up += 1
                p = frames.get(k - 1, {}).get(pid)
                sp = math.hypot(x - p[0], y - p[1]) * 10 if p else 999
                if sp < 40:
                    still += 1; cs_still.append(c); spell[pid] += 1
                else:
                    cs_move.append(c)
                    if spell[pid] >= 10: spells.append(spell[pid])
                    spell[pid] = 0
                # what is going on: a teammate firing within 800 in the last 2 s, else an enemy's shot within 1200 (heard), else quiet
                mate = heard = False
                for q, (sk, sx, sy, sz, st) in last_shot.items():
                    if q == pid or k - sk > 20: continue
                    d = math.dist((sx, sy, sz), (x, y, z))
                    if st == team and d < 800: mate = True
                    elif st != team and d < 1200: heard = True
                cond = 'teammate fighting near' if mate else 'enemy shots heard' if heard else 'quiet'
                cond_frames[cond] += 1
                cstill[cond] += sp < 40
                if sp < 40: cclr[cond].append(c)
                # a peek: away from the edge (clearance > 64) to at it (<= 40)
                if pid in prevc and prevc[pid] > 64 and c <= 40: cond_peeks[cond] += 1
                prevc[pid] = c
        for pid, n in spell.items():
            if n >= 10: spells.append(n)
    print(f"{src.split('/')[-1]}: on roofs {100*up/tot:.0f}% of the time, standing {100*still/max(up,1):.0f}% of that")
    print(f"   edge distance (node clearance) standing median {statistics.median(cs_still) if cs_still else 0:.0f}, moving {statistics.median(cs_move) if cs_move else 0:.0f}; "
          f"standing at the middle (clearance >= 96) {100*sum(c >= 96 for c in cs_still)/max(len(cs_still),1):.0f}% of standing")
    print(f"   holds of 1 s+: {len(spells)}, median {statistics.median(spells)/10 if spells else 0:.1f} s, 90th pct {sorted(spells)[int(len(spells)*0.9)]/10 if spells else 0:.1f} s")
    for cnd in ('quiet', 'enemy shots heard', 'teammate fighting near'):
        m = cond_frames[cnd] / 600
        print(f"   {cnd:24s} {100*cond_frames[cnd]/max(up,1):3.0f}% of roof time: standing {100*cstill[cnd]/max(cond_frames[cnd],1):.0f}%, standing in the middle {100*sum(c >= 96 for c in cclr[cnd])/max(len(cclr[cnd]),1):.0f}%, peeks to the edge {cond_peeks[cnd]/max(m,1e-9):.2f}/min")
