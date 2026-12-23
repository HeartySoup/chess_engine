"""Fits how sure an idea of the game plan is (choose_ideas in src/plan.cpp).

    plan_check data/plan_dev2.txt --features > features.tsv
    python tools/plan_fit.py features.tsv

Each line of the features is an idea that some line of the engine showed, and
whether much stronger play from the same position carried it out too. This
fits the chance of that (logistic regression) from what the plan can know: how
many of the lines show it, how early, what kind of idea it is, and how many
proven causes point to it (--no-causes leaves these out, to compare). It prints
the numbers for plan.cpp, and how well they do on positions left out of the
fit (in five parts: each part is judged by a fit on the other four).
"""
import math, sys
from collections import defaultdict

PLAIN = "--no-causes" in sys.argv  # to see what the causes add
rows = [l.rstrip("\n").split("\t") for l in open(sys.argv[1], encoding="utf-8")]
head, rows = rows[0], [dict(zip(rows[0], r)) for r in rows[1:]]
kinds = []
for r in rows:
    if r["idea"] not in kinds: kinds.append(r["idea"])

def features(r):
    others, of = int(r["others"]), int(r["othersof"])
    ply = min(int(r["ply"]), 12)
    f = {"base": 1.0, "expected": float(r["expected"]), "played": (int(r["played"]) + int(r["again"])) / 3,
         "all": float(int(r["expected"]) and int(r["played"]) + int(r["again"]) == 3),
         "others": others / of if of else 0.0, "ply": ply / 10}
    if not PLAIN:
        causes = int(r["causes"])
        f["cause"], f["more"] = float(causes > 0), float(min(max(causes - 1, 0), 3))
    f["kind " + r["idea"]] = 1.0
    return f

data = [(int(r["position"]), features(r), int(r["true"]), r) for r in rows]

def fit(samples, l2=2.0, rounds=400, rate=1.0):
    w, grad2 = defaultdict(float), defaultdict(lambda: 1e-8)
    for _ in range(rounds):  # AdaGrad on the whole set each time
        g = defaultdict(float)
        for _, f, y, _r in samples:
            p = 1 / (1 + math.exp(-sum(w[k] * v for k, v in f.items())))
            for k, v in f.items(): g[k] += (p - y) * v
        for k in g:
            if k.startswith("kind"): g[k] += l2 * w[k]  # rare kinds stay near the average
            grad2[k] += g[k] ** 2
            w[k] -= rate * g[k] / math.sqrt(grad2[k])
    return w

def chance(w, f): return 1 / (1 + math.exp(-sum(w.get(k, 0) * v for k, v in f.items())))

judged = []
for part in range(5):
    w = fit([d for d in data if d[0] % 5 != part])
    judged += [(chance(w, f), y, r, n) for n, f, y, r in data if n % 5 == part]
positions = len({d[0] for d in data})
print(f"{len(data)} ideas in {positions} positions, {sum(d[2] for d in data)} of them true")
loss = [-math.log(p if y else 1 - p) for p, y, _, _ in judged]
print(f"surprise per idea (less is better): {sum(loss) / len(loss):.4f}")
print("\nsaid sure   ideas   true   (left-out positions)")
for lo in range(0, 100, 10):
    b = [y for p, y, _, _ in judged if lo <= p * 100 < lo + 10]
    if b: print(f"  {lo:2}-{lo+10}%  {len(b):6}  {100*sum(b)/len(b):4.0f}%")
print("\ntell from    true    found    per position   positions with one")
total = sum(y for _, y, _, _ in judged)
for t in (0.3, 0.35, 0.4, 0.45, 0.5, 0.55, 0.6, 0.65, 0.7):
    b = [(y, n) for p, y, _, n in judged if p >= t]
    if b: print(f"  {t:.2f}      {100*sum(y for y, _ in b)/len(b):4.0f}%   {100*sum(y for y, _ in b)/total:4.0f}%      {len(b)/positions:4.1f}           {100*len({n for _, n in b})/positions:4.0f}%")
print("\nby kind, told from 0.50:   told   true")
for k in kinds:
    b = [y for p, y, r, _ in judged if p >= 0.5 and r["idea"] == k]
    print(f"  {k:24} {len(b):5}  {100*sum(b)/len(b) if b else 0:4.0f}%")
w = fit(data)
print("\nfor plan.cpp:")
for k in ("base", "expected", "played", "all", "others", "ply") + (() if PLAIN else ("cause", "more")): print(f"  {k:10} {w[k]:6.2f}")
for k in kinds: print(f"  {k:24} {w['kind ' + k]:6.2f}")
