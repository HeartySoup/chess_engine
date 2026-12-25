// Mistakes that people made in real games, for the tools that measure the
// review's explanations.
#pragma once

#include <algorithm>
#include <cstdio>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "explain.h"
#include "notation.h"
#include "play_out.h"

inline double points(LineScore s) { return (win_chances(s) + 1) / 2; }

// The clear win in the line after `m`, as the review card tells it: `m` and the
// line, or nothing.
inline std::vector<Move> tactic_after(const Board& b, Move m, TranspositionTable& tt) {
    WinningLine w(b, {m});
    while (!w.done()) {
        const auto lines = plan_lines(look(w.position(), 200000, 2, tt));
        if (lines.empty()) break;
        w.answer(lines[0].moves, lines[0].score, lines.size() > 1 ? std::optional(lines[1].score) : std::nullopt);
    }
    const std::vector<Move> line = w.line();
    return tell(b, line, 1).empty() ? std::vector<Move>() : line;
}

struct Mistake {
    std::string id;
    Board before;
    Move played;
    double lost = 0;
    std::optional<Board> earlier = std::nullopt;  // before the opponent's last move ...
    Move last = Move();                           // ... which was this one
};

// By how many points the side to move can expect less after `m`.
inline double cost(const Board& b, Move m, std::uint64_t nodes, TranspositionTable& tt) {
    const auto best = plan_lines(look(b, nodes, 1, tt));
    if (best.empty() || best[0].moves[0] == m) return 0;
    Board after = b;
    after.make_move(m);
    if (over(after)) return 0;
    const auto answer = plan_lines(look(after, nodes, 1, tt));
    return answer.empty() ? 0 : points(best[0].score) - (1 - points(answer[0].score));
}

// One mistake of a game from human_games.py, picked at random from those that
// a quick look finds and a longer one confirms.
inline std::optional<Mistake> human_mistake(const std::string& game, std::mt19937& random, TranspositionTable& tt, double least = 0.05) {
    if (game.empty()) return std::nullopt;  // (left out, to look at the others again)
    std::istringstream words(game);
    std::string number, white, black, san;
    words >> number >> white >> black;
    Board b;
    std::vector<Mistake> maybe;
    Board earlier;
    Move last;
    for (int ply = 0; words >> san; ++ply) {
        std::string error;
        const Move m = parse_san(b, san, error);
        if (m.is_null()) { std::printf("game %s: can't read %s\n", number.c_str(), san.c_str()); return std::nullopt; }
        if (ply >= 12 && cost(b, m, 30000, tt) >= 0.04) maybe.push_back({number + "_" + (b.side_to_move() == WHITE ? white : black), b, m, 0, earlier, last});
        earlier = b;
        last = m;
        b.make_move(m);
    }
    std::shuffle(maybe.begin(), maybe.end(), random);
    for (Mistake& x : maybe) {
        tt.clear();
        x.lost = cost(x.before, x.played, 1000000, tt);
        if (x.lost >= least) return x;
    }
    return std::nullopt;
}
