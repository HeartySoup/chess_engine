"""What holds up: puts the three measurements of each link together.

  python tools/cause_report.py [IDEA]     reads data/cause_test*.tsv, data/links_test.tsv, src/causes.cpp's list
                                          and writes data/reasons.tsv

A link is a REASON if taking the cause off the board takes the idea away more
often than like changes that leave the cause there. As thousands of links are
tested, only 1 in 20 of those called reasons may be there by luck
(Benjamini-Hochberg). It's a COMPANION if there was enough to go by and the
idea stayed just as often: the pattern comes along with the idea, but isn't
why. Everything else is open: too few positions to say.
A CONDITION is a reason that the idea can't be without ("your pawn is passed",
to push the passed pawn): true, but no news.
"""
import csv
import glob
import math
import os
import subprocess
import sys
from collections import Counter, defaultdict

ENOUGH = 25


def together(files):
    """One row for each link, from all rounds of cause_test."""
    parts = defaultdict(list)
    for name in files:
        for r in csv.DictReader(open(name, encoding="utf-8"), delimiter="\t"):
            parts[r["effect"], r["about"], r["cause"], r["and"]].append([float(r[k]) for k in ("positions", "kept", "gone", "difference", "error")])
    rows = []
    for (effect, about, cause, second), p in parts.items():
        n = sum(x[0] for x in p)
        mean = [sum(x[0] * x[i] for x in p) / n for i in (1, 2, 3)]
        squares = sum(x[4] ** 2 * x[0] * (x[0] - 1) + x[0] * (x[3] - mean[2]) ** 2 for x in p)
        rows.append({"effect": effect, "about": about, "cause": cause, "and": second, "positions": int(n), "kept": mean[0], "gone": mean[1],
                     "difference": mean[2], "error": math.sqrt(squares / n / (n - 1))})
    return rows


def main():
    listed = subprocess.run([os.path.abspath("out/build/x64-debug/cause_study.exe"), "--list"], capture_output=True, text=True).stdout
    words = {line.split()[0]: line.split(None, 1)[1] for line in listed.splitlines() if " " in line}
    seen = {(r["cause"], r["effect"]): r for r in csv.DictReader(open("data/links_test.tsv", encoding="utf-8"), delimiter="\t")}
    learnt = {(r["cause"], r["effect"]): r for r in csv.DictReader(open("data/links_learn.tsv", encoding="utf-8"), delimiter="\t")}
    rows = together(sorted(glob.glob("data/cause_test*.tsv")))
    tested = []
    for r in rows:
        if r["positions"] < ENOUGH:
            continue
        r["z"] = r["difference"] / max(r["error"], 0.01)
        r["p"] = 0.5 * math.erfc(r["z"] / math.sqrt(2))
        tested.append(r)
    tested.sort(key=lambda r: r["p"])
    limit = 0
    for i, r in enumerate(tested, 1):
        if r["p"] <= 0.05 * i / len(tested):
            limit = i
    for i, r in enumerate(tested):
        # How much of the idea hangs on the cause.
        r["share"] = r["difference"] / r["kept"] if r["kept"] else 0
        if i < limit and r["share"] >= 0.2:
            r["verdict"] = "reason"
            s = learnt.get((r["cause"], r["effect"]))
            if s and float(s["expected"]) < 0.12 * float(s["rate"]) and float(s["coverage"]) > 0.9 and r["gone"] < 0.05:
                r["verdict"] = "condition"
        elif r["difference"] + 1.64 * r["error"] < 0.2 * r["kept"]:
            r["verdict"] = "companion"
        else:
            r["verdict"] = "open"
    print(f"{len(rows)} links tested, {len(tested)} in {ENOUGH} positions or more:", dict(Counter(r["verdict"] for r in tested)))
    reasons = [r for r in tested if r["verdict"] == "reason"]
    plan = [r for r in reasons if r["effect"][0].isupper() or r["effect"].startswith("they")]
    links = {(r["cause"], r["and"], r["effect"]) for r in reasons}
    print(f"different links that are reasons: {len(links)}, to plan ideas (either side): {len({(r['cause'], r['and'], r['effect']) for r in plan})}")
    print(f"causes that are a reason for something: {len({r['cause'] for r in reasons})}, for a plan idea: {len({r['cause'] for r in plan})}")
    print(f"ideas and events with a reason: {len({r['effect'] for r in reasons})}")
    by = defaultdict(list)
    for r in tested:
        by[r["effect"]].append(r)
    only = sys.argv[1] if len(sys.argv) > 1 else None
    for effect in sorted(by, key=lambda e: (e[0] == "[", e.startswith("t"), e)):
        if only and effect != only:
            continue
        good = sorted((r for r in by[effect] if r["verdict"] == "reason"), key=lambda r: -r["share"])
        fake = [r for r in by[effect] if r["verdict"] == "companion"]
        print(f"\n{effect}: {len(good)} reasons, {len(fake)} companions")
        for r in good[: 100 if only else 5]:
            s = seen.get((r["cause"], effect))
            how = f"{100 * float(s['rate']):4.0f}% vs {100 * float(s['expected']):3.0f}%" if s and not r["and"] else " " * 13
            print(f"   {how}  idea stays {100 * r['kept']:3.0f}% -> {100 * r['gone']:3.0f}%  ({r['positions']})  {words.get(r['cause'], r['cause'])}" + (" + " + words.get(r["and"], r["and"]) if r["and"] else ""))
        for r in sorted(fake, key=lambda r: -r["positions"])[: 100 if only else 2]:
            print(f"   not why:       idea stays {100 * r['kept']:3.0f}% -> {100 * r['gone']:3.0f}%  ({r['positions']})  {words.get(r['cause'], r['cause'])}")
    with open("data/reasons.tsv", "w", encoding="utf-8", newline="\n") as out:
        out.write("verdict\teffect\tabout\tcause\tand\tpositions\tkept\tgone\trate\texpected\ttext\n")
        for r in tested:
            s = seen.get((r["cause"], r["effect"]), {})
            out.write("\t".join(map(str, (r["verdict"], r["effect"], r["about"], r["cause"], r["and"], r["positions"], r["kept"], r["gone"], s.get("rate", ""), s.get("expected", ""), words.get(r["cause"], "")))) + "\n")


main()
