import sys, math, collections
def load(paths):
    # (src,file,round) -> k -> list of (trail, team, x,y,z, pitch,yaw, vh, shot)
    R = collections.defaultdict(lambda: collections.defaultdict(list))
    for p in paths:
        for l in open(p):
            f = l.split()
            if len(f) < 13: continue
            R[(p, f[10], f[11])][int(f[1])].append((f[0], int(f[12]), float(f[2]), float(f[3]), float(f[4]), float(f[5]), float(f[6]), int(f[7]), int(f[9])))
    return R
def angle_to(s, e):
    ex, ey, ez = s[2], s[3], s[4] + s[7]
    dx, dy, dz = e[2]-ex, e[3]-ey, (e[4]+8)-ez
    d = math.sqrt(dx*dx+dy*dy+dz*dz) or 1
    p, y = math.radians(s[5]), math.radians(s[6])
    fx, fy, fz = math.cos(p)*math.cos(y), math.cos(p)*math.sin(y), -math.sin(p)
    return math.degrees(math.acos(max(-1, min(1, (fx*dx+fy*dy+fz*dz)/d)))), d
def run(name, paths):
    R = load(paths)
    cat = collections.Counter(); n = 0; pre = 0; prehit = 0
    for key, frames in R.items():
        for k, rows in frames.items():
            for s in rows:
                if not s[8]: continue
                n += 1
                best = 999; bd = 0
                for e in rows:
                    if e[1] == s[1]: continue
                    a, d = angle_to(s, e)
                    if a < best: best, bd = a, d
                c = 'on an enemy (<3 deg)' if best < 3 else '3-10 deg' if best < 10 else '10-30 deg' if best < 30 else 'nobody within 30 deg'
                cat[c] += 1
                if best >= 10:
                    pre += 1
                    # does an enemy come within 10 deg of this aim in the next second?
                    hit = False
                    for k2 in range(k+1, k+11):
                        for e in frames.get(k2, []):
                            if e[1] != s[1] and angle_to(s, e)[0] < 10: hit = True; break
                        if hit: break
                    prehit += hit
    print(f"{name}: {n} firing frames")
    for c in ['on an enemy (<3 deg)', '3-10 deg', '10-30 deg', 'nobody within 30 deg']:
        print(f"  {c:24} {100*cat[c]/n:4.0f}%")
    print(f"  of the shots 10+ deg off everyone: {100*prehit/max(pre,1):.0f}% had an enemy come into that aim within 1 s (prefire at a spot)")
run('players', [sys.argv[1]])
run('bots', sys.argv[2:])
