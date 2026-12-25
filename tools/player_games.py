"""Picks players with many games, for study_games: does what goes wrong in one
half of a player's games go wrong in the other half, too?

    python tools/player_games.py data/lichess_2013_01/FILE.pgn.zst data/player_games.pgn [players] [games each]

From a month of the Lichess open database (database.lichess.org, CC0). Only
slower games (8 minutes or more for 40 moves) of at least 20 moves. The names
aren't kept: the players are called P1, P2, ..., and their opponents "other".
Needs Python 3.14, which can unpack .zst. The players come in a random order,
so the first half of the file is as good a sample as the second.
"""
import io, random, re, sys
from collections import defaultdict
from compression import zstd

PLAYERS = int(sys.argv[3]) if len(sys.argv) > 3 else 60
EACH = int(sys.argv[4]) if len(sys.argv) > 4 else 40
found = defaultdict(list)
tags = {}
with zstd.open(sys.argv[1]) as raw:
    for line in io.TextIOWrapper(raw, encoding="utf-8", errors="replace"):
        line = line.strip()
        if line.startswith("["):
            m = re.match(r'\[(\w+) "(.*)"\]$', line)
            if m: tags[m[1]] = m[2]
            continue
        if not line: continue
        t, tags = tags, {}
        clock = re.match(r"(\d+)\+(\d+)$", t.get("TimeControl", ""))
        if not clock or int(clock[1]) + 40 * int(clock[2]) < 480: continue
        if "BOT" in (t.get("WhiteTitle"), t.get("BlackTitle")): continue
        if not (t.get("WhiteElo", "").isdigit() and t.get("BlackElo", "").isdigit()): continue
        moves = re.sub(r"\{[^}]*\}", " ", line)
        if len([w for w in moves.split() if not re.match(r"\d+\.|1-0$|0-1$|1/2-1/2$|\*$|\$\d", w)]) < 40: continue
        for side in ("White", "Black"):
            found[t[side]].append((side, t["WhiteElo"], t["BlackElo"], t["Result"], moves))
random.seed(2013)
players = sorted(p for p in found if len(found[p]) >= EACH)
random.shuffle(players)
with open(sys.argv[2], "w", encoding="ascii", newline="\n") as out:
    for n, player in enumerate(players[:PLAYERS], 1):
        # Mixed, so that both halves are from all of the month.
        for i, (side, white, black, result, moves) in enumerate(random.sample(found[player], EACH)):
            names = (f"P{n}", "other") if side == "White" else ("other", f"P{n}")
            out.write(f'[Date "{i + 1}"]\n[White "{names[0]}"]\n[Black "{names[1]}"]\n[Result "{result}"]\n[WhiteElo "{white}"]\n[BlackElo "{black}"]\n\n{moves}\n\n')
print(f"{len(players)} players have {EACH} games or more; {min(len(players), PLAYERS)} written")
