# Reads what tools/swap_check wrote: which trades help the side that has something?
# For every imbalance and every kind of trade: what the side to move gains (points,
# Stockfish) if it has the thing, against if the other side has it. Half the
# difference is what the thing is worth in that trade. Learned on one half of the
# games, and shown for the other half next to it.
import math, re, sys
from collections import defaultdict

rows = []
for file in sys.argv[1:]:
    for l in open(file):
        f = l.rstrip("\n").split("\t")
        if len(f) < 10: continue
        seen = {k.strip(): int(v) for k, v in re.findall(r"([A-Za-z][A-Za-z0-9 \-]*)=(-?\d+)", f[9])}
        if "hangs" in seen: continue
        rows.append((int(f[0]), f[2], int(f[4]), [float(x) for x in f[5:9]], seen, f[1]))
print(len(rows), "trades in", len({r[5] for r in rows}), "positions")

# Do the two engines agree on who gains?
for least in (0.04, 0.08, 0.12, 0.2):
    told = [r for r in rows if abs(r[3][3] - r[3][2]) >= least]
    ok = sum((r[3][3] - r[3][2]) * (r[3][1] - r[3][0]) > 0 for r in told)
    sure = sum((1 if r[3][3] > r[3][2] else -1) * (r[3][1] - r[3][0]) >= 0.02 for r in told)
    print(f"ours says it changes {least:.2f}: {len(told)} ({100*len(told)/len(rows):.0f}%), Stockfish the same way {100*ok/max(1,len(told)):.0f}%, by 0.02 at least {100*sure/max(1,len(told)):.0f}%")

GROUPS = {"queens": {"QQ"}, "rooks": {"RR"}, "minor pieces": {"BB", "BN", "NB", "NN"}, "any": {"QQ", "RR", "BB", "BN", "NB", "NN"}}
LEAST = defaultdict(lambda: 10, lead=2, pieces=1, aimed=2, exposed=20, room=6, out=2, passers=1, weakpawns=1, score=60)
names = sorted({k for r in rows for k in r[4]} - {"calm", "phase", "hangs"} - {k for r in rows for k in r[4] if re.match(r"f\d", k)})

def stat(some, name):
    g = defaultdict(list)
    for r in some:
        v = r[4].get(name, 0)
        if abs(v) < LEAST[name]: continue
        d = r[3][1] - r[3][0]
        g[1 if v > 0 else -1].append(d)
    a, b = g[1], g[-1]
    if len(a) < 25 or len(b) < 25: return None
    m = lambda x: sum(x) / len(x)
    var = lambda x: sum((y - m(x)) ** 2 for y in x) / (len(x) - 1) / len(x)
    worth = (m(a) - m(b)) / 2
    return worth, worth / (math.sqrt(var(a) + var(b)) / 2), len(a) + len(b), sum(x > 0 for x in a) + sum(x < 0 for x in b)

for group, kinds in GROUPS.items():
    print(f"\n{group}: what a trade brings to the side that has ... (points, one half of the games | the other half)")
    lines = []
    for name in names:
        s = [stat([r for r in rows if r[1] in kinds and r[0] % 2 == h], name) for h in (0, 1)]
        if None in s: continue
        lines.append((abs(s[0][1]), f"  {name:22s} {s[0][0]:+.3f} ({s[0][1]:+5.1f})  {s[1][0]:+.3f} ({s[1][1]:+5.1f})   good for it in {100*(s[0][3]+s[1][3])/(s[0][2]+s[1][2]):.0f}% of {s[0][2]+s[1][2]}"))
    for _, l in sorted(lines, reverse=True): print(l)

# All of them together (a ridge fit on one half): what still counts next to the
# others, and is the reason with the biggest share right on the other half?
FACTS = "FOREVER HELD HITS_PAWNS HITS_PIECES AT_KING ROOM OPEN_FILE HALF_FILE SEVENTH BLOCKS GUARDS FREES CRAMPS ENTRY MIDDLE WAKES BEHIND_PASSED LEVER CHASES P_CRAMPS FIXES RANK P_FREES P_PASSED SUPPORTS AIR BARES MENDS T_ROOM T_OWN_BAD T_THEIR_BAD T_AT_YOU T_AT_THEM T_GUARD T_THEIR_POST T_OWN_POST T_THEIR_PAIR T_OWN_PAIR T_AHEAD T_BEHIND T_QUEENS T_BLOCKER T_COLOR".split()
def solve(a, b):
    n = len(b); m = [r[:] + [y] for r, y in zip(a, b)]
    for i in range(n):
        p = max(range(i, n), key=lambda k: abs(m[k][i])); m[i], m[p] = m[p], m[i]
        for k in range(i + 1, n):
            f = m[k][i] / m[i][i]
            if f: m[k] = [x - f * y for x, y in zip(m[k], m[i])]
    x = [0.0] * n
    for i in range(n - 1, -1, -1): x[i] = (m[i][n] - sum(m[i][k] * x[k] for k in range(i + 1, n))) / m[i][i]
    return x
SKIP = {"calm", "phase", "score", "pieces", "exposed", "room"}
for group, kinds in GROUPS.items():
    if group == "any": continue
    some = [r for r in rows if r[1] in kinds]
    use = sorted(k for k in {k for r in some for k in r[4]} - SKIP if sum(abs(r[4].get(k, 0)) > 0 for r in some) >= 60)
    scale = {k: (sum(r[4].get(k, 0) ** 2 for r in some) / max(1, sum(r[4].get(k, 0) != 0 for r in some))) ** 0.5 for k in use}
    vec = lambda r: [max(-2.5, min(2.5, r[4].get(k, 0) / scale[k])) for k in use]
    def fit(part):
        X = [vec(r) + [1.0] for r in part]; y = [max(-0.3, min(0.3, r[3][1] - r[3][0])) for r in part]; n = len(use) + 1
        A = [[sum(x[i] * x[j] for x in X) + (20 if i == j else 0) for j in range(n)] for i in range(n)]
        return solve(A, [sum(x[i] * t for x, t in zip(X, y)) for i in range(n)])
    w = [fit([r for r in some if r[0] % 2 == h]) for h in (0, 1)]
    print(f"\n{group}, all together ({len(some)}): share of each in points, per usual size | other half")
    for k, a, b in sorted(zip(use, w[0], w[1]), key=lambda t: -abs(t[1] + t[2])):
        name = FACTS[int(k[1:])] if re.match(r"f\d", k) else k
        if a * b > 0 and min(abs(a), abs(b)) >= 0.004: print(f"  {name:20s} {a:+.3f} {b:+.3f}   usual size {scale[k]:.0f}")
    # On the other half: trades that clearly change something. Does what is seen say which way?
    for least in (0.05, 0.1):
        ok = n = 0
        for h in (0, 1):
            for r in some:
                if r[0] % 2 == h: continue
                g = r[3][1] - r[3][0]
                if abs(g) < least: continue
                guess = sum(a * b for a, b in zip(vec(r), w[h]))
                n += 1; ok += guess * g > 0
        print(f"  a change of {least} or more: what is seen names the right side in {100*ok/max(1,n):.0f}% of {n}")
