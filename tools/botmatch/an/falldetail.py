import sys, collections
# each damaging fall: where from, how far, and what came before it -
# a jump that came back down (rose 20+ in the 1.5 s before, landed at or
# below where it left), a jump onto lower ground, or a walk off an edge
src = sys.argv[1]
tracks = collections.defaultdict(list)
for l in open(src):
    f = l.split()
    if len(f) < 13: continue
    tracks[(f[10], f[11], f[0])].append((int(f[1]), float(f[2]), float(f[3]), float(f[4])))
mins = sum(len(v) for v in tracks.values()) / 600
kinds = collections.Counter(); out = []
for key, pts in tracks.items():
    pts.sort(); zs = {f: (x, y, z) for f, x, y, z in pts}; last = pts[-1][0]
    fr = [p[0] for p in pts]; i = 0
    while i < len(fr) - 3:
        f = fr[i]
        if all(g in zs for g in (f, f+1, f+2)) and -11 <= zs[f+2][2] - 2*zs[f+1][2] + zs[f][2] <= -5:
            j = f; md = 0
            while j+2 in zs and -11 <= zs[j+2][2] - 2*zs[j+1][2] + zs[j][2] <= -5:
                md = max(md, zs[j][2]-zs[j+1][2], zs[j+1][2]-zs[j+2][2]); j += 1
            if j+3 in zs: md = max(md, zs[j+2][2]-zs[j+3][2])
            if j - f >= 2 and md > 52:
                land = zs.get(j+3) or zs.get(j+2) or zs[j+1]
                back = [zs[g] for g in range(f-15, f) if g in zs]
                start = back[0] if back else zs[f]
                peak = max([p[2] for p in back] + [zs[f][2]])
                rose = peak - start[2] > 20
                if rose and land[2] <= start[2] + 8: k = 'jump came back down'
                elif rose: k = 'jump up, landed lower than peak'
                else: k = 'off an edge'
                ok = last - j > 20
                kinds[(k, 'survived' if ok else 'died')] += 1
                out.append((k, ok, round(start[0]), round(start[1]), round(start[2]), round(peak), round(land[2]), round(peak-land[2])))
            i = fr.index(j) + 1 if j in fr else i + 1
            continue
        i += 1
print(f'{src} ({mins:.0f} min)')
for k, v in sorted(kinds.items()): print(f'  {k[0]:32s} {k[1]:8s} {v:3d}  {v/mins:.3f}/min')
if len(sys.argv) > 2:
    for o in sorted(out): print('   ', o)
