#pragma once

// The neural network that judges positions for the search (an "NNUE").
//
// The hand-written evaluation (evaluate.h) adds up a few hundred numbers that
// each have a meaning: a doubled pawn, a safe king. This one has about 400,000
// numbers without names, found by showing it millions of positions together
// with what Stockfish thought of them (tools/nnue_train.py). It judges far
// better, but it can't say why. So the search uses the network, and everything
// that explains something keeps using the hand-written evaluation.
//
// How it works, for one position:
//
//   1. 768 yes/no questions: "is there a <one of 12 pieces> on <one of 64
//      squares>?" Every question has a row of HIDDEN numbers. Add up the rows
//      of the pieces that are there. The sum is called an accumulator. There
//      are two: the board as White sees it, and as Black sees it. If a view's
//      king stands on files e to h, that view is mirrored left to right.
//   2. Squeeze each number into 0..1 and square it.
//   3. Multiply by another row of weights (one of 8, by how many pieces are
//      left) and add it all up: the evaluation.
//
// Why it's fast: a move only changes 2 to 4 of the 768 answers. So instead of
// adding up 32 rows again, take the last position's accumulator, subtract the
// piece's row for the old square and add the one for the new square.
// ("NNUE" is "efficiently updatable neural network" read backwards.)

#include <cstdint>
#include <string>

#include "board.h"

namespace network {

inline constexpr int HIDDEN = 512;

// Is there a network to use? (The program has one built in, unless it was
// built without src/network.nnue.)
bool ready();
// Use the one in this file instead. False if it can't be read or doesn't fit.
bool load(const std::string& path);

// Is one side ahead by more than a queen and a minor piece? Few of the positions
// the network learned from were like that, and it can get them badly wrong (a
// knight against queen, two rooks and two minors: "about equal"). On 947 unseen
// positions with 13 points or more between the sides, it named the wrong winner
// in 1.5%, the hand-written evaluation in 0.2%. With less it's the other way
// round, by far. So then the search asks the hand-written one.
bool is_lopsided(const Board& board);

// What a move changes: pieces that appear on squares and pieces that leave them.
struct Changes {
    struct Item { Piece piece; Square square; };
    Item added[2], removed[2];
    int addedCount = 0, removedCount = 0;
};
Changes changes_of(const Board& before, Move m);  // ask before making the move

// The two accumulators of one position.
struct alignas(64) Accumulator {
    std::int16_t values[COLOR_NB][HIDDEN];
    bool known[COLOR_NB] = {};
    bool mirrored[COLOR_NB] = {};
    Changes changes;  // from the position before
};

// The evaluation of `board`, in centipawns for the side to move. line[ply] belongs
// to this board, and line[0] to line[ply - 1] to the positions on the way to it.
// Works out the accumulators it needs, from the nearest one that is known.
int evaluate(const Board& board, Accumulator line[], int ply);
// The same from scratch. Slow: for tests and single questions.
int evaluate(const Board& board);

}  // namespace network
