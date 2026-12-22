"""Picks the links that are worth testing by changing the board (cause_test):

  python tools/cause_pick.py        reads data/links_learn.tsv, data/links_test.tsv and
                                    data/cause_model.tsv, writes data/links_to_test.tsv

Those the competing-causes model kept, and for each idea the 15 confirmed ones
that make the most difference by themselves.
"""
import csv,collections
def rd(n):
    d={}
    for r in csv.DictReader(open(n,encoding='utf-8'),delimiter='\t'):
        x={k:float(r[k]) for k in('units','positions','rate','expected','z','coverage')}; x['unit']=int(r['unit']); d[r['cause'],r['effect']]=x
    return d
a,b=rd('data/links_learn.tsv'),rd('data/links_test.tsv')
def kind(c,u):
    if u==3: return 'position'
    if u in(1,2): return 'empty square'
    side='your' if c.startswith('your.') else 'their'
    if side=='their': return 'their piece or pawn'
    return 'your pawn' if c.startswith('your.pawn.') else 'your piece'
out=collections.OrderedDict()
model=0
for r in csv.DictReader(open('data/cause_model.tsv',encoding='utf-8'),delimiter='\t'):
    if float(r['weight'])<0.3 or r['effect'].startswith(('[best','[moves soon','[a piece goes','[repeats')): continue
    out[r['effect'],r['about'],r['cause'],r['and']]=1; model+=1
by=collections.defaultdict(list)
for k,v in a.items():
    w=b.get(k)
    if not w or v['z']<4.5 or w['z']<3 or k[1].startswith(('[best','[moves soon','[a piece goes','[repeats')): continue
    if v['rate']<1.3*v['expected'] or w['rate']<1.15*w['expected']: continue
    if w['rate']-w['expected']<.03: continue
    by[k[1]].append((w['rate']-w['expected'],k[0],v['unit']))
for e,L in by.items():
    for d,c,u in sorted(L,reverse=True)[:15]: out[e,kind(c,u),c,'']=1
with open('data/links_to_test.tsv','w',encoding='utf-8',newline='\n') as f:
    for k in out: f.write('\t'.join(k)+'\n')
print('from the model',model,'total',len(out),'pairs of causes',sum(1 for k in out if k[3]),'causes',len({k[2] for k in out}))
