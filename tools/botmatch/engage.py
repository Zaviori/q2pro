import sys, math, collections
exec(open(__import__('os').path.join(__import__('os').path.dirname(__file__), 'prefire.py')).read().split("def run")[0])
def run(name, paths):
    R = load(paths)
    tot = 0; near = collections.Counter(); fire = collections.Counter(); w = collections.Counter(); wf = collections.Counter()
    for key, frames in R.items():
        for k, rows in frames.items():
            for s in rows:
                tot += 1
                best = 999; bd = 0
                for e in rows:
                    if e[1] == s[1]: continue
                    a, d = angle_to(s, e)
                    if a < best: best, bd = a, d
                b = '<5' if best < 5 else '5-15' if best < 15 else None
                if b:
                    db = 'near' if bd < 600 else 'far'
                    near[(b, db)] += 1; fire[(b, db)] += s[8]
    print(name)
    for b in ['<5', '5-15']:
        for db in ['near', 'far']:
            k = (b, db)
            print(f"  enemy {b:>4} deg off aim, {db:4} (<600 u): {100*near[k]/tot:4.1f}% of alive frames, firing {100*fire[k]/max(near[k],1):3.0f}%")
run('players', [sys.argv[1]])
run('bots', sys.argv[2:])
