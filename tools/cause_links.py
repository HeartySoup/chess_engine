"""Which links between a pattern on the board and an idea are real?

  cause_study data/cause_dev.txt  --out data/links_dev.tsv
  cause_study data/cause_test.txt --out data/links_test.tsv
  python tools/cause_links.py data/links_dev.tsv data/links_test.tsv [IDEA]

With 821 causes and 153 ideas and events, 125,000 pairs are looked at, and
thousands of them look good by luck. A link counts as found if it's beyond what luck would give
among that many (Benjamini-Hochberg, 1 in 1,000 wrong), and as confirmed if
the second set of positions, which wasn't used for anything before, shows it
too. Small effects are left out however sure they are: the idea has to be
at least 1.3 times as frequent as without the cause (or 1.3 times as rare).
"""
import csv
import math
import sys
from collections import defaultdict


def read(name):
    rows = {}
    for r in csv.DictReader(open(name, encoding="utf-8"), delimiter="\t"):
        rows[r["cause"], r["effect"]] = {k: float(r[k]) for k in ("units", "positions", "rate", "expected", "z", "coverage")}
    return rows


def chance(z):  # two-sided
    return math.erfc(abs(z) / math.sqrt(2))


def main():
    first, second = read(sys.argv[1]), read(sys.argv[2])
    only = sys.argv[3] if len(sys.argv) > 3 else None
    pairs = sorted(first, key=lambda k: chance(first[k]["z"]))
    limit = 0
    for i, k in enumerate(pairs, 1):
        if chance(first[k]["z"]) <= 0.001 * i / len(pairs):
            limit = i
    found = pairs[:limit]

    def factor(r):
        return (r["rate"] + 1e-4) / (r["expected"] + 1e-4)

    needed, ruled_out, more, less, failed, small = [], [], [], [], 0, 0
    for k in found:
        a, b = first[k], second.get(k)
        f = factor(a)
        if max(f, 1 / f) < 1.3:
            small += 1
            continue
        if b is None or b["z"] * a["z"] <= 0 or abs(b["z"]) < 3 or max(factor(b), 1 / factor(b)) < 1.15:
            failed += 1
            continue
        # Without it the idea (almost) can't be: true by definition.
        if f > 1 and a["expected"] < 0.12 * a["rate"] and a["coverage"] > 0.9:
            needed.append(k)
        elif a["rate"] < 0.05 * a["expected"]:
            ruled_out.append(k)  # with it the idea can't be, or hardly
        else:
            (more if f > 1 else less).append(k)
    real = [k for k in more + less if not k[1].startswith("[")]
    print(f"{len({c for c, _ in first})} causes x {len({e for _, e in first})} ideas and happenings = {len(first)} pairs")
    print(f"{len(found)} beyond luck; of these {small} too small to matter, {failed} not confirmed on the other positions")
    print(f"confirmed: {len(more)} make it more likely, {len(less)} less likely, {len(needed)} are conditions of the idea, {len(ruled_out)} rule it out")
    print(f"causes with a confirmed link to an idea: {len({c for c, _ in real})}")
    by = defaultdict(list)
    for k in more + less:
        by[k[1]].append(k)
    for effect in sorted(by, key=lambda e: (e.startswith("["), -len(by[e]))):
        if only and effect != only:
            continue
        links = sorted(by[effect], key=lambda k: -second[k]["z"])
        print(f"\n{effect}: {sum(first[k]['z'] > 0 for k in links)} make it more likely, {sum(first[k]['z'] < 0 for k in links)} less")
        for k in links[: 200 if only else 6]:
            b = second[k]
            print(f"   {k[0]:36} {100 * b['rate']:5.1f}%, without {100 * b['expected']:5.1f}%   z {b['z']:6.1f}   {b['positions']:6.0f} positions, in {100 * b['coverage']:3.0f}% of cases")


main()
