#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "board.h"
#include "move.h"
#include "theme.h"

// ---------------------------------------------------------------------------
// What is the other side after in the long run? Its plan can be read off the same games as
// yours: both sides play their best in them. Half of finding a plan is to know theirs.
//
// The same rule as for your own plan (shared_theme), only for the other side, and only for a
// file, a passed pawn, a weak pawn of yours or a weak square. Measured against Stockfish's
// games on 962 positions: it goes for the same in at least half of them in 34 of 42 (81%; 9 of
// 12 in the 269 that came last). Some other target from the same board: 22%.
//
// Only if the best line does nothing against it. Otherwise it's right in just 16 of 27. That
// isn't because you stop it in time: in Stockfish's games where nobody stops it they go for it
// in only 37% (70% for the others). So "Black has a plan, play against it" isn't told, though
// it sounds good. Nor that it wants to trade (6 of 10).
// ---------------------------------------------------------------------------
struct TheirPlan {
    Theme theme;
    std::string wants;        // "White wants a rook on the open e-file (**14. Re1**): ..."
    std::size_t when = 0;     // which move of the line serves it first
    Bitboard squares = 0;
};
// `start` is your move. Both sets of games start there, and so does the line.
std::optional<TheirPlan> their_plan(const Board& start, const std::vector<std::vector<Move>>& games, const std::vector<std::vector<Move>>& longer, const std::vector<Move>& line);
// The games may start some moves later, when everything is settled. Is what it says about the
// pawns already true now?
bool still_true(const TheirPlan& p, const Board& start, const Board& now);
