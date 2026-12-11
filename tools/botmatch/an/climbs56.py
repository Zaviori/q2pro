import sys, collections
# climbs a single jump cannot make: an airborne stretch (z moving every
# frame) from a ground stretch (z still 2+ frames) to the next, landing more
# than 48 units above the takeoff - onto a roof or box by a double jump
for p in sys.argv[1:]:
    T = collections.defaultdict(dict); n = 0
    for l in open(p):
        f = l.split()
        if len(f) < 13: continue
        T[(f[10], f[11], f[0])][int(f[1])] = float(f[4]); n += 1
    c = collections.Counter(); spots = collections.Counter()
    for zs in T.values():
        fr = sorted(zs); i = 0
        while i < len(fr) - 3:
            k = fr[i]
            # on the ground: still in z for 2 frames
            if k + 1 in zs and abs(zs[k + 1] - zs[k]) < 0.3 and k + 2 in zs and zs[k + 2] - zs[k + 1] > 3:
                z0 = zs[k + 1]; j = k + 2; top = z0
                while j + 1 in zs and abs(zs[j + 1] - zs[j]) >= 0.3 and j - k < 25:
                    top = max(top, zs[j]); j += 1
                if j + 1 in zs:
                    gain = zs[j] - z0
                    if gain > 56:
                        c['climb >56'] += 1
                        if gain > 80: c['climb >80'] += 1
                        if gain > 120: c['climb >120'] += 1
                i = fr.index(j) if j in fr else i + 1
                continue
            i += 1
    m = n / 600
    print(f"{p}: {m:.0f} min - " + ', '.join(f"{k} {v} ({v/m:.2f}/min)" for k, v in sorted(c.items())))
