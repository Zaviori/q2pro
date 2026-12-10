"""diff.py <measure> <bot dump>...: the measure's histogram, players against bots"""
import sys
sys.path.insert(0, __import__("os").path.dirname(__file__))
import score

m = sys.argv[1]
players = score.load(f"{score.S}/players.txt")
bots = {}
for i, p in enumerate(sys.argv[2:]):
    bots.update(score.load(p, f"{i}:"))
pf, _ = score.features(players)
bf, _ = score.features(bots)
a, b = pf[m], bf[m]
ta, tb = sum(a.values()), sum(b.values())
keys = sorted(a.keys() | b.keys(), key=lambda k: -(a[k] / ta + b[k] / tb))[:40]
print(f"{m}: bin, players %, bots %")
for k in sorted(keys, key=str):
    print(f"  {str(k):16} {100 * a[k] / ta:6.1f} {100 * b[k] / tb:6.1f}")
