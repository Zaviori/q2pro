import sys, math, collections
exec(open(__import__('os').path.join(__import__('os').path.dirname(__file__), 'prefire.py')).read().split("def run")[0])
def run(name, paths):
    R = load(paths)
    cat = collections.Counter(); n = 0; dist = collections.Counter(); ts = []
    gaps = collections.Counter(); ng = 0
    for key, frames in R.items():
        first = {}
        for k in sorted(frames):
            for s in frames[k]:
                if s[8] and s[0] not in first:
                    first[s[0]] = k
                    best = 999; bd = 0
                    for e in frames[k]:
                        if e[1] == s[1]: continue
                        a, d = angle_to(s, e)
                        if a < best: best, bd = a, d
                    n += 1; ts.append(k / 10)
                    cat['<5' if best < 5 else '5-15' if best < 15 else '15-45' if best < 45 else '>45'] += 1
                    dist['<600' if bd < 600 else '600-1200' if bd < 1200 else '>1200'] += 1
    ts.sort()
    print(f"{name}: {n} first shots, median {ts[len(ts)//2]:.1f}s, quartiles {ts[len(ts)//4]:.1f} {ts[3*len(ts)//4]:.1f}")
    print("  nearest enemy off the aim:", {k: f"{100*v/n:.0f}%" for k, v in sorted(cat.items())})
    print("  that enemy's distance:", {k: f"{100*v/n:.0f}%" for k, v in sorted(dist.items())})
run('players', [sys.argv[1]])
run('bots', sys.argv[2:])
