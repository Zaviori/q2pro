import sys, collections, json
# per spot (takeoff cell 128, from-z, to-z): players' and bots' rate, and
# the mean takeoff and landing, for the camera
def climbs(p):
    T = collections.defaultdict(dict); n = 0
    for l in open(p):
        f = l.split()
        if len(f) < 13: continue
        T[(f[10], f[11], f[0])][int(f[1])] = (float(f[2]), float(f[3]), float(f[4])); n += 1
    out = collections.defaultdict(list)
    for zs in T.values():
        fr = sorted(zs); i = 0
        while i < len(fr) - 3:
            k = fr[i]
            if k + 1 in zs and abs(zs[k + 1][2] - zs[k][2]) < 0.3 and k + 2 in zs and zs[k + 2][2] - zs[k + 1][2] > 3:
                z0 = zs[k + 1][2]; j = k + 2
                while j + 1 in zs and abs(zs[j + 1][2] - zs[j][2]) >= 0.3 and j - k < 25: j += 1
                if j + 1 in zs and zs[j][2] - z0 > 56:
                    rises = [zs[x + 1][2] - zs[x][2] for x in range(k + 1, j) if x + 1 in zs]
                    if not (len(rises) > 3 and max(rises[:4]) - min(rises[:4]) < 4):
                        a = zs[k + 1]; b = zs[j]
                        out[(int(a[0] // 128) * 128, int(a[1] // 128) * 128, int(z0 // 32) * 32, int(b[2] // 32) * 32)].append((a, b))
                i = fr.index(j) if j in fr else i + 1
                continue
            i += 1
    return out, n / 600
P, pm = climbs(sys.argv[1])
B = collections.defaultdict(list); bm = 0
for p in sys.argv[2:]:
    o, m = climbs(p); bm += m
    for k, v in o.items(): B[k] += v
def mean(lst, i):
    return [sum(x[i][c] for x in lst) / len(lst) for c in range(3)]
rows = []
for k in set(P) | set(B):
    pr = len(P.get(k, [])) / pm; br = len(B.get(k, [])) / bm
    src = P[k] if P.get(k) else B[k]
    rows.append(dict(key=k, players=pr, bots=br, a=mean(src, 0), b=mean(src, 1)))
lag = sorted([r for r in rows if r['players'] > 0.03], key=lambda r: r['bots'] / r['players'])[:6]
fav = sorted([r for r in rows if r['bots'] > 0.03], key=lambda r: -(r['bots'] - r['players']))[:6]
print(f'bots {bm:.0f} min, players {pm:.0f} min')
for name, L in (('players climb, bots rarely', lag), ('bots climb more than players', fav)):
    print(name)
    for r in L:
        print(f"  {r['key']}: players {r['players']:.3f} bots {r['bots']:.3f}  takeoff {[round(x) for x in r['a']]} landing {[round(x) for x in r['b']]}")
json.dump(dict(lag=lag, fav=fav), open('/tmp/claude-1000/s/774365189131/scratchpad/spots.json', 'w'))
