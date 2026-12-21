"""Finds which facts about a mate's final position best match each of
Lichess's mating-pattern themes.

    tactics_check --mate-features data/mate_features.tsv
    python tools/mate_rules.py data/mate_features.tsv [--start FACT] [theme ...]

--start makes every rule begin with that fact (for instance one of the
"ours..." facts: what tactics.cpp says now), to see what would improve it.

The file has one line per mate (ones the classic patterns in tactics.cpp
don't already name): puzzle id, the facts as a string of 0s and 1s, and Lichess's
mate themes. For each theme this searches greedily for an AND of facts (or
of "not" a fact) with the best F1 score, then for a second AND to OR with it.
The result is a starting point for a rule written by hand, not the rule.

Each fact is kept as one big number with a bit per puzzle, so testing a rule
on all the puzzles is a few ANDs and a bit count.
"""

import sys
from collections import Counter


def f1(tp, fp, fn):
    return 2 * tp / (2 * tp + fp + fn) if tp else 0.0


def main():
    args = sys.argv[1:]
    start = None
    if "--start" in args:
        k = args.index("--start")
        start = args[k + 1]
        del args[k:k + 2]
    path, wanted = args[0], args[1:]
    masks, tagsets = [], []
    with open(path) as f:
        names = f.readline().split()[1:]
        for line in f:
            parts = line.rstrip("\n").split("\t")
            masks.append(int(parts[1][::-1], 2))
            tagsets.append(parts[2].split() if len(parts) > 2 else [])
    n = len(masks)
    everyone = (1 << n) - 1

    # facts[i]: bit k set if puzzle k has fact i.
    facts = []
    for i in range(len(names)):
        bits = "".join("1" if m >> i & 1 else "0" for m in reversed(masks))
        facts.append(int(bits, 2))
    literals = [(i, True) for i in range(len(names))] + [(i, False) for i in range(len(names))]

    def bits_of(lit):
        i, positive = lit
        return facts[i] if positive else everyone & ~facts[i]

    themes = Counter(t for ts in tagsets for t in ts)
    for theme in wanted or [t for t, _ in themes.most_common()]:
        label = int("".join("1" if theme in ts else "0" for ts in reversed(tagsets)), 2)
        positives = label.bit_count()

        def score(covered):
            tp = (covered & label).bit_count()
            fp = covered.bit_count() - tp
            return tp, fp, positives - tp

        def grow(already):
            rule, covered, best = [], everyone, f1(*score(already)) if already else 0.0
            if start and not already:
                lit = (names.index(start), True)
                rule, covered = [lit], bits_of(lit)
                best = f1(*score(covered))
            while True:
                trial = []
                for lit in literals:
                    if lit in rule: continue
                    c = covered & bits_of(lit)
                    trial.append((f1(*score(already | c)), lit, c))
                value, lit, c = max(trial, key=lambda t: t[0])
                if value <= best + 1e-6:
                    return rule, (covered if rule else 0), best
                rule.append(lit)
                covered, best = c, value

        def text(rule):
            return " AND ".join(("" if p else "NOT ") + names[i] for i, p in rule)

        first, c1, s1 = grow(0)
        second, c2, s2 = grow(c1)
        tp, fp, fn = score(c1)
        print(f"{theme} ({positives})")
        print(f"  {text(first)}")
        print(f"     tp {tp} fp {fp} fn {fn}  F1 {s1:.3f}")
        if second:
            tp, fp, fn = score(c1 | c2)
            print(f"  OR {text(second)}")
            print(f"     tp {tp} fp {fp} fn {fn}  F1 {s2:.3f}")
        sys.stdout.flush()


if __name__ == "__main__":
    main()
