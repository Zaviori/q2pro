import sys, collections
why = collections.Counter(); tot = 0
for p in sys.argv[1:]:
    L = [l.split() for l in open(p)]
    aim = {}
    for f in L:
        if f and f[0] == 'AIM': aim[(f[2], int(f[1]))] = f
    act = None; last = 0; taken = {}; fired = set()
    for f in L:
        if not f: continue
        if len(f) > 2 and f[1].isdigit(): last = int(f[1])
        if f[0] == 'ACTION!':
            act = last; taken = {}; fired = set(); continue
        if act is None: continue
        if f[0] == 'LOS' and f[4] == 'taken' and f[2] not in taken: taken[f[2]] = int(f[1])
        if f[0] == 'POS' and f[2] in taken and f[2] not in fired and int(f[1]) >= taken[f[2]]:
            a = aim.get((f[2], int(f[1])))
            if a is not None and a[8] != '0':
                fired.add(f[2]); continue
            tot += 1
            if a is None:
                why['no AIM (enemy not in sight now)'] += 1
            elif a[14] != '0': why['reacting'] += 1
            elif a[12] == '5': why['reloading'] += 1
            elif a[12] not in ('0', '3'): why['weapon busy ' + a[12]] += 1
            elif a[10] == '0':
                e = float(a[4]); d = float(a[6])
                why[('aim off ' + ('<5' if e < 5 else '5-15' if e < 15 else '>15')) + (' far' if d > 1200 else ' near')] += 1
            else: why['on target, held (range/ground gate)'] += 1
for k, v in why.most_common(): print(f"  {k:40} {100*v/tot:4.0f}%")
print(tot, "frames")
