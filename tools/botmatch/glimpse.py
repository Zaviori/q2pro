import sys, collections
res = []
for p in sys.argv[1:]:
    L = [l.split() for l in open(p)]
    aim = {}
    for f in L:
        if f and f[0] == 'AIM': aim[(f[2], int(f[1]))] = f
    seen_taken = set(); act = None; last = 0
    for f in L:
        if not f: continue
        if len(f) > 2 and f[1].isdigit(): last = int(f[1])
        if f[0] == 'ACTION!': act = last; seen_taken = set(); continue
        if act is None or f[0] != 'LOS' or f[4] != 'taken': continue
        c = f[2]; fr = int(f[1])
        if c in seen_taken: continue
        seen_taken.add(c)
        a0 = aim.get((c, fr)) or aim.get((c, fr + 1))
        n = 0; mn = 999; fired = False
        while (c, fr + n) in aim or (c, fr + n + 1) in aim:
            a = aim.get((c, fr + n)) or aim.get((c, fr + n + 1))
            mn = min(mn, float(a[4])); fired |= a[8] != '0'; n += 1
        res.append((float(a0[4]) if a0 else None, n, mn, fired, float(f[6])))
e0 = sorted(r[0] for r in res if r[0] is not None)
ln = sorted(r[1] for r in res)
print(len(res), "first sightings in a round")
print("aim error when taken: median %.0f, quartiles %.0f %.0f" % (e0[len(e0)//2], e0[len(e0)//4], e0[3*len(e0)//4]))
print("sighting length (frames): median %d, quartiles %d %d; under 3 frames %d%%" % (ln[len(ln)//2], ln[len(ln)//4], ln[3*len(ln)//4], 100*sum(x < 3 for x in ln)//len(ln)))
print("fired during the first sighting: %d%%" % (100*sum(r[3] for r in res)//len(res)))
for lo, hi in ((0,3),(3,6),(6,12),(12,999)):
    s = [r for r in res if lo <= r[1] < hi]
    if s: print(f"  length {lo}-{hi}: {len(s)}, fired {100*sum(r[3] for r in s)//len(s)}%, best aim error median {sorted(r[2] for r in s)[len(s)//2]:.0f}")
