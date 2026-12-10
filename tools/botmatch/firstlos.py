import sys, collections
lens = collections.Counter(); why = collections.Counter(); n = 0; long_n = 0; long_fired = 0; fov = collections.Counter()
for p in sys.argv[1:]:
    L = [l.split() for l in open(p)]
    los = collections.defaultdict(dict)   # (c,him) -> frame -> status
    fire = set()
    acts = []; last = 0
    for f in L:
        if not f: continue
        if len(f) > 2 and f[1].isdigit(): last = int(f[1])
        if f[0] == 'ACTION!': acts.append(last)
        if f[0] == 'LOS': los[(f[2], f[3])][int(f[1])] = (f[4], float(f[6]))
        if f[0] == 'AIM' and f[8] != '0': fire.add((f[2], int(f[1])))
    for ai, a in enumerate(acts):
        end = acts[ai+1] if ai + 1 < len(acts) else 10**9
        firsts = {}
        for (c, h), fr in los.items():
            for k in sorted(fr):
                if a <= k < end:
                    if c not in firsts or k < firsts[c][0]: firsts[c] = (k, h)
                    break
        for c, (k, h) in firsts.items():
            fr = los[(c, h)]; m = 0
            while k + m in fr: m += 1
            n += 1
            lens['1-2' if m < 3 else '3-9' if m < 10 else '10+'] += 1
            if m >= 10:
                long_n += 1
                fired = any((c, k + j) in fire for j in range(m + 3))
                long_fired += fired
                st = collections.Counter(fr[k + j][0] for j in range(m))
                for s, v in st.items(): fov[s] += v
print(n, "first visible enemies; visible for (frames):", dict(lens))
print(f"of the 10+ frame ones ({long_n}): fired {100*long_fired//max(long_n,1)}%; their frames by status:", dict(fov))
