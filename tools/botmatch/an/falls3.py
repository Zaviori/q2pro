import sys, collections
# free falls at 10 Hz: z curving down under gravity (second difference -5..-11
# for 3+ frames in a row); damaging if the fastest drop in a frame is over
# 52 units (vz over ~548 by the landing). Survived: the trail goes on 2 s+.
def run(tracks, mins, label):
    c = collections.Counter(); spots = collections.Counter()
    for key, pts in tracks.items():
        pts.sort()
        zs = {f: (x, y, z) for f, x, y, z in pts}
        last = pts[-1][0] if pts else 0
        fr = [f for f, *_ in pts]
        i = 0
        while i < len(fr) - 3:
            f = fr[i]
            if all(g in zs for g in (f, f+1, f+2)):
                dd = zs[f+2][2] - 2*zs[f+1][2] + zs[f][2]
                if -11 <= dd <= -5:
                    j = f; maxdrop = 0
                    while j+2 in zs and -11 <= zs[j+2][2] - 2*zs[j+1][2] + zs[j][2] <= -5:
                        maxdrop = max(maxdrop, zs[j][2] - zs[j+1][2], zs[j+1][2] - zs[j+2][2]); j += 1
                    if j - f >= 2:
                        # the landing frame's drop as well
                        if j+3 in zs: maxdrop = max(maxdrop, zs[j+2][2] - zs[j+3][2])
                        if maxdrop > 52:
                            ok = last - j > 20
                            c['survived' if ok else 'died'] += 1
                            if ok: spots[(int(zs[f][0]//128)*128, int(zs[f][1]//128)*128)] += 1
                    i = fr.index(j) + 1 if j in fr else i + 1
                    continue
            i += 1
    print(f"{label}: damaging free falls survived {c['survived']} = {c['survived']/mins:.3f}/min, died within 2 s {c['died']} = {c['died']/mins:.3f}/min")
    return spots
src = sys.argv[1]
tracks = collections.defaultdict(list); frames = 0
if src.endswith('.txt'):
    for l in open(src):
        f = l.split()
        if len(f) < 13: continue
        tracks[(f[10], f[11], f[0])].append((int(f[1]), float(f[2]), float(f[3]), float(f[4]))); frames += 1
else:
    for g in sys.argv[1:]:
        for l in open(g, errors='replace'):
            f = l.split()
            if len(f) > 17 and f[0] == 'POS':
                tracks[(g, f[2])].append((int(f[1]), float(f[3]), float(f[4]), float(f[5]))); frames += 1
sp = run(tracks, frames/600, src.split('/')[-1] + f" ({frames/600:.0f} min)")
print('   from:', sp.most_common(5))
