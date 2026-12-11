import sys, collections, math
# on high ground (z >= 128): share of all time, share of it standing (under
# 40 u/s), and deaths there (a trail ending 1 s+ before its round's last frame)
# per minute up there
for src in sys.argv[1:]:
    tr = collections.defaultdict(list); rend = collections.defaultdict(int)
    for l in open(src):
        f = l.split()
        if len(f) < 13: continue
        k = (f[10], f[11]); fr = int(f[1])
        tr[k + (f[0],)].append((fr, float(f[2]), float(f[3]), float(f[4])))
        rend[k] = max(rend[k], fr)
    n = up = still = deaths = 0
    for key, pts in tr.items():
        pts.sort()
        for i, (fr, x, y, z) in enumerate(pts):
            n += 1
            if z >= 128:
                up += 1
                if i and math.hypot(x - pts[i-1][1], y - pts[i-1][2]) * 10 < 40: still += 1
        if pts and pts[-1][0] < rend[key[:2]] - 10 and pts[-1][3] >= 128: deaths += 1
    print(f"{src.split('/')[-1]}: up high {100*up/n:.0f}% of the time, standing {100*still/max(up,1):.0f}% of that, deaths up there {deaths/(up/600):.2f}/min up there")
