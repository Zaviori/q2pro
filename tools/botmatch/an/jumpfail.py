import sys, collections, math, glob
# players' attempts at each learned jump vs the bots' results on it
S = '/tmp/claude-1000/s/774365189131/scratchpad/navrun'
moves = []
for l in open(S + '/rb3/action/bots/nav/gangsta.moves'):
    if l.startswith('//'): continue
    f = l.split()
    if len(f) < 10: continue
    moves.append((int(f[0]), [float(x) for x in f[4:7]], [float(x) for x in f[7:10]], f[12] if len(f) > 12 else '0'))
# index jump takeoffs by cell
cell = collections.defaultdict(list)
for i, (k, a, b, z2) in enumerate(moves):
    if k == 1:
        cell[(int(a[0] // 64), int(a[1] // 64))].append(i)
T = collections.defaultdict(dict)
for l in open(S + '/players2.txt'):
    f = l.split()
    if len(f) < 13: continue
    T[(f[10], f[11], f[0])][int(f[1])] = (float(f[2]), float(f[3]), float(f[4]))
pa = collections.Counter(); ps = collections.Counter()
for zs in T.values():
    fr = sorted(zs); i = 0
    while i < len(fr) - 3:
        k = fr[i]
        if k + 1 in zs and abs(zs[k + 1][2] - zs[k][2]) < 0.3 and k + 2 in zs and zs[k + 2][2] - zs[k + 1][2] > 3:
            o = zs[k + 1]; j = k + 2
            while j + 1 in zs and abs(zs[j + 1][2] - zs[j][2]) >= 0.3 and j - k < 25: j += 1
            if j + 1 in zs:
                e = zs[j]; d0 = (zs[k + 2][0] - o[0], zs[k + 2][1] - o[1])
                for dx in (-1, 0, 1):
                    for dy in (-1, 0, 1):
                        for mi in cell.get((int(o[0] // 64) + dx, int(o[1] // 64) + dy), []):
                            _, a, b, _ = moves[mi]
                            if math.hypot(o[0] - a[0], o[1] - a[1]) > 40 or abs(o[2] - a[2]) > 24: continue
                            v = (b[0] - a[0], b[1] - a[1]); L = math.hypot(*v); l0 = math.hypot(*d0)
                            if L < 1 or l0 < 1 or (v[0] * d0[0] + v[1] * d0[1]) / (L * l0) < 0.7: continue
                            ok = math.hypot(e[0] - b[0], e[1] - b[1]) < 64 and abs(e[2] - b[2]) < 24
                            short = math.hypot(e[0] - b[0], e[1] - b[1]) < 96 and e[2] < b[2] - 24
                            if ok or short:
                                pa[mi] += 1; ps[mi] += ok
            i = fr.index(j) if j in fr else i + 1
            continue
        i += 1
ba = collections.Counter(); bm = collections.Counter()
for p in sys.argv[1:]:
    for g in glob.glob(S + '/games/' + p + '?.log'):
        for l in open(g):
            if l.startswith('MVEND'):
                f = l.split(); d = dict(zip(f[3::2], f[4::2]))
                if d['kind'] == '1':
                    mi = int(d['move']); ba[mi] += 1; bm[mi] += int(d['made'])
# by the players' success on the jump
rows = []
for mi in ba:
    if pa[mi] >= 5:
        rows.append((ps[mi] / pa[mi], bm[mi] / ba[mi], ba[mi], mi))
groups = [(0, .5), (.5, .7), (.7, .85), (.85, 1.01)]
print('players\' success on the jump  jumps  bot tries  bots made')
for lo, hi in groups:
    g = [r for r in rows if lo <= r[0] < hi]
    if not g: continue
    t = sum(r[2] for r in g); m = sum(r[1] * r[2] for r in g)
    pl = sum(r[0] for r in g) / len(g)
    print(f'  {int(lo*100):3d}-{min(int(hi*100),100):3d}% (avg {pl*100:3.0f}%)   {len(g):4d}   {t:5d}     {100*m/t:3.0f}%')
nop = sum(ba[mi] for mi in ba if pa[mi] < 5)
print(f'bot tries on jumps players hardly tried from that spot (<5 attempts): {nop} of {sum(ba.values())}, made {100*sum(bm[mi] for mi in ba if pa[mi]<5)/max(nop,1):.0f}%')
worst = sorted([r for r in rows if r[2] >= 4], key=lambda r: r[1] - r[0])[:10]
print('bots worst against players (players, bots, bot tries, move, a -> b):')
for r in worst:
    _, a, b, z2 = moves[r[3]]
    print(f'  {r[0]*100:3.0f}% {r[1]*100:3.0f}% {r[2]:3d}  #{r[3]} z2 {z2}  ({a[0]:.0f} {a[1]:.0f} {a[2]:.0f}) -> ({b[0]:.0f} {b[1]:.0f} {b[2]:.0f})')
