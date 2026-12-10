import sys, collections
def stats(paths):
    tr = collections.defaultdict(list)
    for p in paths:
        for l in open(p):
            f = l.split()
            if len(f) < 10: continue
            tr[p + f[0]].append((int(f[1]), float(f[2]), float(f[3]), float(f[4]), int(f[8]), int(f[9])))
    frames = shots = trails = shooters = 0
    bursts = 0; wf = collections.Counter(); ws = collections.Counter(); first = []
    for k, s in tr.items():
        s.sort(); trails += 1; frames += len(s)
        sh = [x for x in s if x[5]]
        shots += len(sh)
        if sh: shooters += 1; first.append(sh[0][0] - s[0][0])
        prev = -99
        for x in s:
            wf[x[4]] += 1
            if x[5]:
                ws[x[4]] += 1
                if x[0] - prev > 10: bursts += 1
                prev = x[0]
    mins = frames / 600
    print(f"  trails (player-rounds) {trails}, alive minutes {mins:.0f}")
    print(f"  firing frames per alive minute {shots / mins:.1f}, bursts (gaps >1s) per alive minute {bursts / mins:.2f}")
    print(f"  rounds with any shot {100 * shooters / trails:.0f}%, median first shot {sorted(first)[len(first)//2]/10 if first else 0:.1f} s after ACTION")
    print("  per weapon (share of time held, firing frames per minute held):", ", ".join(f"w{w} {100*wf[w]/frames:.0f}% {ws[w]/(wf[w]/600):.1f}" for w, _ in wf.most_common(5)))
for name, ps in (("players", [sys.argv[1]]), ("bots", sys.argv[2:])):
    print(name); stats(ps)
