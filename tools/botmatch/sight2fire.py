import sys, collections, re
# per bot per round: ACTION -> first AIM (noticed, in sight) -> first fire; and react field
for p in sys.argv[1:]:
    pass
rows = []
for p in sys.argv[1:]:
    act = None; last = 0; seen = {}; fired = {}; reactc = collections.Counter()
    for l in open(p):
        f = l.split()
        if not f: continue
        if f[0] in ('POS', 'AIM', 'DECIDE', 'MVF') and len(f) > 2 and f[1].isdigit():
            last = int(f[1])
        if l.startswith('ACTION!'):
            if act is not None:
                for c in seen: rows.append((seen[c] - act, fired.get(c, None)))
            act = last; seen = {}; fired = {}
            continue
        if act is None or f[0] != 'AIM': continue
        fr = int(f[1]); c = f[2]
        if c not in seen: seen[c] = fr
        if f[8] != '0' and c not in fired: fired[c] = fr - act
ss = sorted(r[0] for r in rows)
fd = sorted(r[1] - r[0] for r in rows if r[1] is not None)
ff = sorted(r[1] for r in rows if r[1] is not None)
q = lambda a: f"median {a[len(a)//2]/10:.1f}s (quartiles {a[len(a)//4]/10:.1f}, {a[3*len(a)//4]/10:.1f})"
print(f"bot-rounds with a sighting {len(rows)}; ACTION -> first sight {q(ss)}")
print(f"first sight -> first fire {q(fd)}; never fired after the sight {sum(r[1] is None for r in rows)}")
print(f"ACTION -> first fire {q(ff)}")
