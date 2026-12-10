import sys, collections
rows = []
for p in sys.argv[1:]:
    act = None; last = 0; st = {}
    def flush():
        for c, d in st.items(): rows.append(d)
    for l in open(p):
        f = l.split()
        if not f: continue
        if len(f) > 2 and f[1].isdigit(): last = int(f[1])
        if l.startswith('ACTION!'):
            if act is not None: flush()
            act = last; st = {}; continue
        if act is None: continue
        if f[0] == 'LOS':
            d = st.setdefault(f[2], {'los': None, 'taken': None, 'fire': None, 'why': collections.Counter()})
            fr = int(f[1]) - act
            if d['los'] is None: d['los'] = fr; d['dist'] = float(f[6])
            if f[4] == 'taken' and d['taken'] is None: d['taken'] = fr
            if d['taken'] is None: d['why'][f[4]] += 1
        if f[0] == 'AIM' and f[8] != '0':
            d = st.get(f[2])
            if d and d['fire'] is None: d['fire'] = int(f[1]) - act
    if act is not None: flush()
q = lambda a: f"median {a[len(a)//2]/10:.1f}s (quartiles {a[len(a)//4]/10:.1f}, {a[3*len(a)//4]/10:.1f})" if a else "-"
print(len(rows), "bot-rounds with an enemy visible")
print("ACTION -> first visible enemy:", q(sorted(r['los'] for r in rows)))
print("visible -> taken:", q(sorted(r['taken'] - r['los'] for r in rows if r['taken'] is not None)))
print("taken -> first fire:", q(sorted(r['fire'] - r['taken'] for r in rows if r['fire'] is not None and r['taken'] is not None)))
w = collections.Counter()
for r in rows: w.update(r['why'])
print("frames visible before taken, by why:", dict(w))
print("first visible distance >1200:", sum(r['dist'] > 1200 for r in rows), "of", len(rows))
