"""Fits which weak squares and pawns matter (find_weaknesses in src/plan.cpp).

    plan_check data/plan_dev2.txt --weak > weak.tsv
    python tools/weak_fit.py weak.tsv

Each line is a hole or a weak pawn on the board, and whether much stronger
play went for it. Most holes never matter (about 6% are used), and what the
board shows hardly tells which ones do; what the plan's own play-outs do with
them tells much more. So this fits the chance (logistic regression) from
those. It prints the numbers for plan.cpp, and how well they do on positions
left out of the fit (in five parts, each judged by a fit on the other four).
"""
import math, sys
from collections import defaultdict

rows = [l.rstrip("\n").split("\t") for l in open(sys.argv[1], encoding="utf-8")]
rows = [dict(zip(rows[0], r)) for r in rows[1:]]

def features(r):
    played, expected = int(r["played"]) / 3, float(r["expected"])
    return {"base": 1.0, "expected": expected, "played": played, "all": float(expected and played == 1),
            "there": float(r["there"]), "pawn": float(r["pawn"])}

def fit(samples, l2=1.0, rounds=300):
    # The same features come up again and again: count each combination once.
    groups = defaultdict(lambda: [0, 0])
    for f, y in samples:
        g = groups[tuple(sorted(f.items()))]
        g[0] += 1; g[1] += y
    w, seen = defaultdict(float), defaultdict(lambda: 1e-8)
    for _ in range(rounds):
        g = defaultdict(float)
        for f, (n, y) in groups.items():
            p = 1 / (1 + math.exp(-sum(w[k] * v for k, v in f)))
            for k, v in f: g[k] += (n * p - y) * v
        for k in g:
            if k != "base": g[k] += l2 * w[k]
            seen[k] += g[k] ** 2
            w[k] -= g[k] / math.sqrt(seen[k])
    return w

def chance(w, f): return 1 / (1 + math.exp(-sum(w.get(k, 0) * v for k, v in f.items())))

data = [(int(r["position"]), features(r), int(r["used"]), r) for r in rows]
positions = 1 + max(n for n, _, _, _ in data)
judged = []
for part in range(5):
    w = fit([(f, y) for n, f, y, _ in data if n % 5 != part])
    judged += [(chance(w, f), y, n, r) for n, f, y, r in data if n % 5 == part]
for pawn, name in (("0", "weak squares"), ("1", "weak pawns")):
    part = [(p, y) for p, y, _, r in judged if r["pawn"] == pawn]
    total = sum(y for _, y in part)
    print(f"\n{len(part)} {name} in {positions} positions, {100*total/len(part):.1f}% used\ntell from    used    found    per position")
    for t in (0.2, 0.3, 0.4, 0.5, 0.6, 0.7, 0.8):
        b = [y for p, y in part if p >= t]
        if b: print(f"  {t:.2f}      {100*sum(b)/len(b):4.0f}%   {100*sum(b)/total:4.0f}%      {len(b)/positions:5.2f}")
    print("said sure  number   used")
    for lo in range(0, 100, 10):
        b = [y for p, y in part if lo <= 100 * p < lo + 10]
        if b: print(f"  {lo:2}-{lo+10}%  {len(b):5}  {100*sum(b)/len(b):4.0f}%")
w = fit([(f, y) for _, f, y, _ in data])
print("\nfor plan.cpp:")
for k in ("base", "expected", "played", "all", "there", "pawn"): print(f"  {k:8} {w[k]:6.2f}")
