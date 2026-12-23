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

Some causes say two things: "your king can walk to e5, and from there it
attacks a pawn". To see if the second part matters while the first stays true:

  python tools/card_check.py --parts    writes data/part_links.tsv
  cause_test data/part_links.tsv POSITIONS --wanted 150 --out data/part_test.tsv
  python tools/card_check.py --parts-result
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


def bases(c):
    """The first part of a cause that says two things, if it has one: a cause that has to stay for testing the rest."""
    side,k=c.split('.',1) if c.split('.')[0] in('your','their') else ('',c)
    S=lambda x:[side+'.'+x]; other={'your':'their','their':'your'}.get(side)
    if k.startswith('king_walk.'): return S('king_walk.any')
    if k.startswith('pawn_step.'): return S('pawn_step.any')
    if k.startswith('knight_to.') and k!='knight_to.two_moves': return S('knight_to.any')
    if re.match(r'post\.\w+\.knight',k): return S('post.any.knight')
    if k.startswith('one_guard.'): return S('one_guard.any')
    if k.startswith('pawn.runner_'): return S('pawn.runner')
    if k=='hole.knight_there_next': return S('hole')+[other+'.post.any.knight']
    if k=='hole.before_weak_pawn': return S('hole')
    if k.startswith('hole.'): return S('hole')
    if k in('file.open_empty','file.only_open'): return ['file.open']
    if k=='file.rook_can_open': return ['file.open']
    if k=='file.rook_can_half_open': return S('file.half_open')
    if k.startswith('pawn.passed_'): return S('pawn.passed')
    if k.startswith('pawn.weak_'): return S('pawn.weak')
    if k in('pawn.lever_at_base','pawn.safe_lever'): return S('pawn.lever')
    m=re.match(r'(outnumbered|hanging)\.(\w+)',k)
    if m: return S('attacked.'+m[2])
    if k in('pawn.hanging','pawn.weak_guarded_once'): return S('pawn.loose') if k=='pawn.hanging' else S('pawn.weak')
    if k=='pawn.neighbour_attacked': return S('pawn.one_neighbour')
    return []


def together(a, b):
    """Two rounds of the same link as one."""
    n, m = int(a["positions"]), int(b["positions"])
    mean = {k: (n * float(a[k]) + m * float(b[k])) / (n + m) for k in ("kept", "gone", "difference")}
    squares = sum(c * (c - 1) * float(r["error"]) ** 2 + c * (float(r["difference"]) - mean["difference"]) ** 2 for c, r in ((n, a), (m, b)))
    return {"positions": n + m, "error": math.sqrt(squares / (n + m) / (n + m - 1)), **mean}


def parts_result():
    for r in csv.DictReader(open("data/part_test.tsv", encoding="utf-8"), delimiter="\t"):
        n, kept, gone, off, error = int(r["positions"]), *(float(r[k]) for k in ("kept", "gone", "difference", "error"))
        say = ("too rare" if n < 15 else "matters" if off >= 1.64 * max(error, 0.01) and off >= 0.2 * kept
               else "NOTHING" if off + 1.64 * error < 0.2 * kept else "unclear")
        print(f"{say:9} {r['effect']:22} {r['about']:20} {r['cause']:34} {100 * kept:3.0f}% -> {100 * gone:3.0f}%  ({n})  {r['and']}")


def main():
    if "--parts-result" in sys.argv:
        return parts_result()
    if "--parts" in sys.argv:
        with open("data/part_links.tsv", "w", encoding="utf-8", newline="\n") as out:
            out.writelines(dict.fromkeys(f"{idea}\t{KINDS[a]}\t{c}\t\t{b}\n" for idea, a, c, _ in table() if a != "ANYWHERE" for b in bases(c)))
        return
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
