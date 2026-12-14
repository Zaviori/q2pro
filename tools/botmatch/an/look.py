import sys, math, collections
sys.path.insert(0, "/home/antti/q2pro-demo-nav/tools/botmatch")
from score import load, angd
S = "/home/antti/q2pro-bots-scratch"
def feats(trails):
    H = collections.defaultdict(collections.Counter)
    for fr in trails.values():
        fr.sort()
        shots = [f[0] for f in fr if f[8]]; si = 0
        for i in range(2, len(fr)):
            z, a, b = fr[i-2], fr[i-1], fr[i]
            if b[0] != a[0]+1 or a[0] != z[0]+1: continue
            sp = math.hypot(b[1]-a[1], b[2]-a[2])*10
            if sp > 1200: continue
            k = b[0]
            while si < len(shots) and shots[si] < k-10: si += 1
            fight = si < len(shots) and abs(shots[si]-k) <= 10
            turn = angd(b[5], a[5]); dp = abs(b[4]-a[4])
            ctx = ["all", "fight" if fight else "calm", "still" if sp < 50 else "run" if sp > 200 else "walk",
                   "t<5s" if k-41 < 50 else "t<15s" if k-41 < 150 else "t>15s", "air" if abs(b[3]-a[3]) > 4 else "flat"]
            tb = 0 if turn < 0.5 else 1 if turn < 3 else 2 if turn < 9 else 3 if turn < 20 else 4 if turn < 45 else 5 if turn < 90 else 6
            pb = max(-9, min(9, int(b[4]//5)))
            db = 0 if dp < 0.3 else 1 if dp < 2 else 2 if dp < 6 else 3 if dp < 15 else 4
            # turn sign change: jitter
            t1 = (b[5]-a[5]+180) % 360-180; t0 = (a[5]-z[5]+180) % 360-180
            rev = "same" if t1*t0 > 0 else "rev" if t1*t0 < 0 else "zero"
            for c in ctx:
                H["turn", c][tb] += 1; H["pitch", c][pb] += 1; H["dpitch", c][db] += 1
            if abs(t1) > 1 and abs(t0) > 1: H["rev", "all"][rev] += 1
            # accel of turn
            H["turnchg", "all"][min(int(abs(t1-t0)//3), 12)] += 1
    return H
def ov(a, b):
    ta, tb = sum(a.values()), sum(b.values())
    return sum(min(a[k]/ta, b[k]/tb) for k in a.keys() | b.keys()) if ta and tb else 0
P = feats(load(f"{S}/players.txt"))
bots = {}
for i, p in enumerate(sys.argv[1:]): bots.update(load(p, f"{i}:"))
B = feats(bots)
TL = ["0", "<3", "<9", "<20", "<45", "<90", "90+"]
for key in sorted(P):
    a, b = B[key], P[key]; ta, tb = sum(a.values()), sum(b.values())
    if not ta: continue
    ks = sorted(a.keys() | b.keys(), key=lambda x: (str(type(x)), x))
    print("%-7s %-6s ov %.2f share b %.2f p %.2f |" % (key[0], key[1], ov(a, b), ta/sum(B[key[0], "all"].values()), tb/sum(P[key[0], "all"].values())),
          " ".join("%s:%d/%d" % (TL[k] if key[0] == "turn" else k, round(100*a[k]/ta), round(100*b[k]/tb)) for k in ks))
