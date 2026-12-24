// Lets the engine play a position out, for the tools that measure the plan.
#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

#include "movegen.h"
#include "plan.h"
#include "search.h"
#include "tt.h"

constexpr int PLIES = 12;  // how far

inline SearchReport look(const Board& b, std::uint64_t nodes, int lines, TranspositionTable& tt) {
    SearchLimits limits;
    limits.nodes = nodes;
    SearchOptions options;
    options.multiPv = lines;
    std::atomic<bool> stop{false};
    SearchReport last{};
    search(b, limits, options, tt, stop, [&](const SearchReport& r) { last = r; });
    return last;
}

// What the engine saw, as the plan's builders want it.
inline std::vector<PlanLine> plan_lines(const SearchReport& r) {
    auto line = [](int score, const std::vector<Move>& moves) {
        PlanLine l;
        if (is_mate_score(score)) l.score.mateIn = mate_in_moves(score);
        else l.score.cp = score;
        l.moves = moves;
        return l;
    };
    std::vector<PlanLine> lines;
    if (!r.pv.empty()) lines.push_back(line(r.score, r.pv));
    for (const SearchLine& l : r.others) lines.push_back(line(l.score, l.pv));
    return lines;
}

inline bool over(const Board& b) {
    MoveList moves;
    generate_legal_moves(b, moves);
    return moves.size() == 0 || b.halfmove_clock() >= 100 || b.repetitions() >= 1 || b.is_insufficient_material();
}

inline std::string score_text(int v) { return is_mate_score(v) ? "#" + std::to_string(mate_in_moves(v)) : std::to_string(v); }

inline std::string moves_text(const std::vector<Move>& moves) {
    std::string s;
    for (Move m : moves) s += " " + m.to_uci();
    return s;
}

// Plays on from after `moves`, looking anew at every position.
inline std::vector<Move> play_out(const Board& start, std::vector<Move> moves, std::uint64_t nodes, TranspositionTable& tt) {
    Board b = start;
    for (Move m : moves) b.make_move(m);
    while (int(moves.size()) < PLIES && !over(b)) {
        const SearchReport r = look(b, nodes, 1, tt);
        if (r.pv.empty()) break;
        moves.push_back(r.pv[0]);
        b.make_move(r.pv[0]);
    }
    return moves;
}
