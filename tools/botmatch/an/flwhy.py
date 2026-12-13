import sys,collections
# flwhy.py log...: the frames on the bot library's paths (no piece, no move, no man in sight) by why no piece was taken
N={0:'?',1:'bandaging',2:'hurt by unseen / dodge / peek',3:'round not on',4:'enemy',5:'move busy',6:'wait after a piece let go',7:'wait',8:'wait: climb handed to the nav',9:'roof / ledge / perch goal',10:'no piece starts near here',11:'pieces near, all filtered out',12:'pieces left, none walkable/picked'}
C=collections.defaultdict(list); tot=0; runs=[]; cur={}
pre=collections.Counter()
for p in sys.argv[1:]:
    for l in open(p,errors='replace'):
        if l.startswith('POS '):
            a=l.split()
            if len(a)<21: continue
            tot+=1
            k=(p,a[2])
            if a[7]=='0' and a[8]=='0' and a[17]=='0':
                C[int(a[18])].append(float(a[6])); cur[k]=cur.get(k,0)+1
            elif k in cur: runs.append(cur.pop(k))
        elif l.startswith('FLNONE '):
            a=l.split(); pre[(int(a[8])+int(a[9])>0, int(a[11])+int(a[12])>0)]+=1
n=sum(len(v) for v in C.values())
print('  on the bot library\'s paths: %.1f%% of alive frames'%(100*n/tot))
for k,v in sorted(C.items(),key=lambda x:-len(x[1])):
    v.sort(); print('    %-36s %5.1f%% of all (%4.1f%% of these) | median %3.0f u/s, stood %2.0f%%'%(N.get(k,k),100*len(v)/tot,100*len(v)/n,v[len(v)//2],100*sum(x<50 for x in v)/len(v)))
runs.sort()
if runs: print('  a stretch on them: median %.1f s, p75 %.1f s, p90 %.1f s; %d stretches'%(runs[len(runs)//2]/10,runs[3*len(runs)//4]/10,runs[9*len(runs)//10]/10,len(runs)))
t=sum(pre.values())
if t: print('  no piece taken %d times: none starts near %d%%, some near but all filtered %d%%, some left but none taken %d%%'%(t,100*pre[(False,False)]/t,100*pre[(True,False)]/t,100*pre[(True,True)]/t))
