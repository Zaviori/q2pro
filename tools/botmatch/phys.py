import sys, math, collections
def load(paths, limit=900000):
    by = {}
    n = 0
    for p in paths:
        for l in open(p):
            n += 1
            if n > limit: break
            x = l.split()
            by.setdefault((p, x[0]), []).append((int(x[1]), float(x[2]), float(x[3]), float(x[4])))
    return by
def h(c, n, keys):
    return "  ".join(f"{k} {100*c[k]/max(n,1):.1f}%" for k in keys)
def run(name, paths):
    by = load(paths)
    air = 0; dvx = collections.Counter()
    launch = collections.Counter(); nl = 0
    kick = 0; nk = 0
    land = collections.Counter(); nland = 0
    spd = collections.Counter(); ng = 0
    for tr in by.values():
        for i in range(3, len(tr)):
            a, b, c, d = tr[i-3:i+1]
            if d[0] - a[0] != 3: continue
            v = [((y[1]-x[1])*10, (y[2]-x[2])*10, (y[3]-x[3])*10) for x, y in ((a,b),(b,c),(c,d))]
            az1, az2 = v[1][2]-v[0][2], v[2][2]-v[1][2]
            sxy = [math.hypot(q[0], q[1]) for q in v]
            if max(sxy) > 1500: continue        # teleport/respawn
            # ballistic: gravity on both steps
            if -110 < az1 < -50 and -110 < az2 < -50:
                air += 1
                dv = math.hypot(v[2][0]-v[1][0], v[2][1]-v[1][1])
                dvx['<40' if dv < 40 else '40-100' if dv < 100 else '100-200' if dv < 200 else '>200'] += 1
            # launch: flat then up
            if abs(v[0][2]) < 5 and abs(v[1][2]) < 5 and v[2][2] > 100:
                nl += 1
                vz = v[2][2] + 40   # sample mid-frame: add back half a frame's gravity
                launch['<300' if vz < 300 else '300-360' if vz < 360 else '360-420' if vz < 420 else '>420'] += 1
                launch['xy>400'] += sxy[2] > 400
            # mid-air kick: falling/ballistic then vz jumps up while still in air (next step ballistic again)
            if -110 < az1 < -50:
                nk += 1
                if az2 > 60 and v[2][2] > 30 and abs(v[1][2]) > 30: kick += 1
            # landing: falling fast then flat; xy speed change
            if v[0][2] < -150 and abs(v[2][2]) < 5 and abs(v[1][2]) < 400:
                nland += 1
                drop = sxy[0] - sxy[2]
                land['stop(>150 lost)' if drop > 150 else 'slow(60-150)' if drop > 60 else 'keep'] += 1
            # ground speed
            if all(abs(q[2]) < 3 for q in v):
                ng += 1
                spd['>330' if sxy[1] > 330 else 'ok'] += 1
    print(name)
    print(f"  in air (ballistic) {air}: horiz velocity change per 0.1 s: " + h(dvx, air, ['<40','40-100','100-200','>200']))
    print(f"  launches {nl}: vz " + h(launch, nl, ['<300','300-360','360-420','>420','xy>400']))
    print(f"  mid-air upward kicks: {100*kick/max(nk,1):.2f}% of air frames")
    print(f"  landings {nland}: " + h(land, nland, ['keep','slow(60-150)','stop(>150 lost)']))
    print(f"  ground frames over 330 u/s: {100*spd['>330']/max(ng,1):.1f}%")
run('players', [sys.argv[1]])
run('bots', sys.argv[2:])
