#pragma once

#include <optional>
#include <string>
#include <vector>

#include "board.h"
#include "imbalance.h"
#include "move.h"
#include "swaps.h"

// ---------------------------------------------------------------------------
// "You have the better knights and bishops." And now? This says which moves of the
// best line put a strength to work, and against what: "17. Nh4 goes for the pawn on
// g6, and 18. Nb5 for the queen on c7". Only if two of the first moves do that, and the
// first of them soon: then Stockfish's best line goes for at least one of the same targets
// in 100 of 113 (for both in 48); with one such move only in 59%. (tools/strength_check)
// ---------------------------------------------------------------------------
struct StrengthUse {
    std::string text;            // whole sentences, moves in bold
    std::vector<Move> moves;     // the line up to the last of them
    Bitboard squares = 0;        // what they go for
    struct Step { int index; Move move; Bitboard targets; };
    std::vector<Step> steps;
};
// Which of the first own moves of the line do something with it. None if it's the
// other side's, or if those pieces go for nothing.
std::optional<StrengthUse> use_strength(const Board& start, const std::vector<Move>& line, const Imbalance& i);

// ---------------------------------------------------------------------------
// A rook (and pawns) against two minor pieces. Counting says 5 + pawns against 6, but
// that is not how it is. Stockfish, on 1,324 such positions of real games:
//
//   rook and one pawn      the two pieces are better in 71%, the rook in 13%
//   rook and two pawns     about even: 31% and 43%
//   rook and three pawns   8% and 81%
//
// What to do with it was tested by taking one pair off the board (219 positions). It
// helps the side with the rook, or hurts it:
//
//   a pair of rooks              80%    9%
//   its knight for a bishop      81%   10%
//   a pair of bishops            66%   20%
//   the queens                   39%   39%
//
// So the rook wants to be the only one, and the queens don't matter. What the pair
// would do on this very board is asked as well (SwapStudent::tried), and only if our
// engine says 0.04 points or more it's told as advice: then Stockfish says that the trade
// helps in 92 of 103. (Between 0 and 0.04 it's a coin toss, whatever the average says.)
// ---------------------------------------------------------------------------
struct RookForTwo {
    Color rook = WHITE;  // who has the rook
    int pawns = 0;       // how many pawns more that side has
};
std::optional<RookForTwo> rook_for_two(const Board& b);
// "Two pieces are usually worth more than that", for the first sentence.
std::string worth_text(const RookForTwo& r);
// What to do with it, for the side to move. `name`, and the sentences.
struct RookForTwoWords { std::string name, text; bool good = true; };
RookForTwoWords rook_for_two_words(const Board& b, const std::vector<Move>& line, const RookForTwo& r, const std::vector<SwapStudent::Tried>& tried);
