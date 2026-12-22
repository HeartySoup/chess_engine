"""Which reasons of the plan's cards (src/reasons.cpp) hold up on fresh positions.

  python tools/card_check.py --links    writes data/card_links.tsv: every line of the table, for cause_test
  python tools/card_check.py --rare     the same for data/card_links2.tsv, but only those that came up too rarely
                                        to say: for another round on more positions (data/card_test2.tsv)
  python tools/card_check.py            reads data/card_test*.tsv, what cause_test made of them, and says
                                        what has to go

The table was picked from the study's best links, and the best of many always
look a bit better than they are. So each is tested again, with

  cause_test data/card_links.tsv data/cause_fresh.txt --out data/card_test.tsv

on positions the study never saw. A reason stays if, in 15 of them or more,
taking the cause away takes away at least a fifth of the idea, beyond luck.
"""
import csv
import glob
import math
import re
import sys

KINDS = {"OURS": "your piece", "OUR_PAWNS": "your pawn", "THEIRS": "their piece or pawn", "EMPTY": "empty square", "ANYWHERE": "position"}


def table():
    header = open("src/plan.h", encoding="utf-8").read().split("enum class IdeaKind")[1].split("COUNT")[0]
    names = re.findall(r"^\s{4}([A-Z_]+),", header, re.M)
    code = open("src/plan.cpp", encoding="utf-8").read()
    code = code[code.index("const char* idea_name"):]
    idea = dict(zip(names, re.findall(r'"([^"]+)"', code[:code.index("};")])))
    for kind, about, cause, text in re.findall(r'\{K::(\w+), ([A-Z_ |]+), "([^"]+)", \d+, "([^"]+)"\}', open("src/reasons.cpp", encoding="utf-8").read()):
        for a in about.split(" | "):
            yield idea[kind], a, cause, text


def together(a, b):
    """Two rounds of the same link as one."""
    n, m = int(a["positions"]), int(b["positions"])
    mean = {k: (n * float(a[k]) + m * float(b[k])) / (n + m) for k in ("kept", "gone", "difference")}
    squares = sum(c * (c - 1) * float(r["error"]) ** 2 + c * (float(r["difference"]) - mean["difference"]) ** 2 for c, r in ((n, a), (m, b)))
    return {"positions": n + m, "error": math.sqrt(squares / (n + m) / (n + m - 1)), **mean}


def main():
    if "--links" in sys.argv:
        with open("data/card_links.tsv", "w", encoding="utf-8", newline="\n") as out:
            for idea, about, cause, _ in table():
                out.write(f"{idea}\t{KINDS[about]}\t{cause}\t\n")
        return
    seen = {}
    for name in ["data/card_test.tsv"] if "--rare" in sys.argv else sorted(glob.glob("data/card_test*.tsv")):
        for r in csv.DictReader(open(name, encoding="utf-8"), delimiter="\t"):
            key = r["effect"], r["about"], r["cause"]
            seen[key] = together(seen[key], r) if key in seen else r
    if "--rare" in sys.argv:
        with open("data/card_links2.tsv", "w", encoding="utf-8", newline="\n") as out:
            for idea, about, cause, _ in table():
                if int(seen.get((idea, KINDS[about], cause), {"positions": 0})["positions"]) < 15:
                    out.write(f"{idea}\t{KINDS[about]}\t{cause}\t\n")
        return
    count = {"stays": 0, "goes": 0}
    kept = gone = 0
    for idea, about, cause, text in table():
        r = seen.get((idea, KINDS[about], cause))
        n = int(r["positions"]) if r else 0
        k, g, d, e = (float(r[x]) for x in ("kept", "gone", "difference", "error")) if r else (0, 0, 0, 1)
        good = n >= 15 and d >= 1.64 * max(e, 0.01) and d >= 0.2 * k
        count["stays" if good else "goes"] += 1
        if good:
            kept, gone = kept + k, gone + g
        print(f"{'stays' if good else 'GOES '} {idea:24}{about:10}{cause:32}{100 * k:4.0f}% ->{100 * g:4.0f}%  ({n})  {text}")
    print(count, f"those that stay, on average: {100 * kept / count['stays']:.0f}% -> {100 * gone / count['stays']:.0f}%")


main()
