import sys, collections, math
# Nv1: by where the last man is when it begins (512-cells), where the ahead
# team is 5 s on (256-cells): is there one place they go?
rounds = collections.defaultdict(lambda: collections.defaultdict(dict))
for l in open(sys.argv[1]):
    f = l.split()
    if len(f) < 13: continue
    rounds[(f[10], f[11])][int(f[1])][f[0]] = (float(f[2]), float(f[3]), float(f[4]), f[12])
by_target = collections.defaultdict(lambda: collections.defaultdict(set))
cases = collections.defaultdict(int)
for key, frames in rounds.items():
    began = {}
    for k in sorted(frames):
        rows = frames[k]
        teams = collections.defaultdict(list)
        for pid, (x, y, z, t) in rows.items(): teams[t].append((pid, (x, y, z)))
        if len(teams) != 2: continue
        for own, mine in teams.items():
            theirs = [v for t, vs in teams.items() if t != own for v in vs]
            if len(mine) >= 2 and len(theirs) == 1:
                if own not in began:
                    e = theirs[0][1]
                    began[own] = (k, (int(e[0]) // 512, int(e[1]) // 512, int(e[2]) // 128))
                k0, tc = began[own]
                if k - k0 == 50:
                    cases[tc] += 1
                    for pid, p in mine:
                        by_target[tc][(int(p[0]) // 256, int(p[1]) // 256, int(p[2]) // 128)].add((key, pid))
print("last man's area (512 cells) with 25+ cases: the ahead team's commonest spot 5 s on")
for tc, n in sorted(cases.items(), key=lambda kv: -kv[1]):
    if n < 25: continue
    d = by_target[tc]
    tot = sum(len(v) for v in d.values())
    top = sorted(d.items(), key=lambda kv: -len(kv[1]))[:2]
    print(f"   him at x {tc[0]*512} y {tc[1]*512} z {tc[2]*128}: {n} cases, {tot} attackers; top spot {top[0][0][0]*256},{top[0][0][1]*256},z{top[0][0][2]*128} {100*len(top[0][1])/tot:.0f}%, next {100*len(top[1][1])/tot:.0f}%, spots used {len(d)}")
