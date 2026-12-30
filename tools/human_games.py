"""Picks games between people for quiet_check --human, from a month of the
Lichess open database (database.lichess.org, CC0).

    python tools/human_games.py data/lichess_2013_01/FILE.pgn.zst data/human_games.txt [batch, or first-last]

A batch (1, 2, ...) never has games of the ones before it, so there are always
fresh ones to check on.
Only slower games (8 minutes or more for 40 moves) of at least 20 moves that
didn't end on time, as many from each of four levels of rating. Needs Python
3.14, which can unpack .zst. One line per game: a number, the two ratings and
the moves. The names of the players and the links are left out.
"""
import io, random, re, sys
from compression import zstd

EACH = 400  # games per level
LEVELS = [(0, 1500), (1500, 1700), (1700, 1900), (1900, 4000)]
found = [[] for _ in LEVELS]
tags, games = {}, 0
with zstd.open(sys.argv[1]) as raw:
    for line in io.TextIOWrapper(raw, encoding="utf-8", errors="replace"):
        line = line.strip()
        if line.startswith("["):
            m = re.match(r'\[(\w+) "(.*)"\]$', line)
            if m: tags[m[1]] = m[2]
            continue
        if not line: continue
        games += 1
        t, tags = tags, {}
        clock = re.match(r"(\d+)\+(\d+)$", t.get("TimeControl", ""))
        if not clock or int(clock[1]) + 40 * int(clock[2]) < 480: continue
        if t.get("Termination") != "Normal" or "BOT" in (t.get("WhiteTitle"), t.get("BlackTitle")): continue
        if not (t.get("WhiteElo", "").isdigit() and t.get("BlackElo", "").isdigit()): continue
        text = re.sub(r"\{[^}]*\}", " ", line)
        moves = [w.rstrip("!?") for w in text.split() if not re.match(r"\d+\.|1-0$|0-1$|1/2-1/2$|\*$|\$\d", w)]
        if len(moves) < 40: continue
        white, black = int(t["WhiteElo"]), int(t["BlackElo"])
        for level, (low, high) in enumerate(LEVELS):
            if low <= (white + black) / 2 < high: found[level].append((white, black, moves))
print(f"{games} games, of these fit:", ", ".join(f"{len(f)} rated {a}-{b}" for f, (a, b) in zip(found, LEVELS)))
random.seed(2013)
batches = [int(n) for n in (sys.argv[3] if len(sys.argv) > 3 else "1").split("-")]
picked = []
for batch in range(1, batches[-1] + 1):
    if batch <= batches[0]: picked = []
    for f in found:
        chosen = set(random.sample(range(len(f)), min(EACH, len(f))))
        picked += [f[i] for i in chosen]
        f[:] = [g for i, g in enumerate(f) if i not in chosen]
random.shuffle(picked)  # so that any part of the file has all levels
with open(sys.argv[2], "w", encoding="ascii", newline="\n") as out:
    for n, (white, black, moves) in enumerate(picked): out.write(f"{n} {white} {black} {' '.join(moves)}\n")
print(len(picked), "written")
