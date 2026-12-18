#pragma once

// Piece values and piece-square tables: the numbers evaluation is built from.

#include <array>

#include "types.h"

// ---------------------------------------------------------------------------
// Score: a value in two halves, one for the middlegame and one for the
// endgame. Pieces are worth different amounts, and want different squares,
// at different stages of the game (a king hides in the middlegame and comes
// out to fight in the endgame), so the engine keeps both numbers and blends
// them by how much material is left (see taper() in evaluate.h).
// ---------------------------------------------------------------------------
struct Score {
    int mg = 0;  // middlegame
    int eg = 0;  // endgame

    constexpr Score& operator+=(Score o) { mg += o.mg; eg += o.eg; return *this; }
    constexpr Score& operator-=(Score o) { mg -= o.mg; eg -= o.eg; return *this; }
    friend constexpr Score operator+(Score a, Score b) { return a += b; }
    friend constexpr Score operator-(Score a, Score b) { return a -= b; }
    friend constexpr Score operator-(Score a) { return {-a.mg, -a.eg}; }
    friend constexpr Score operator*(Score a, int n) { return {a.mg * n, a.eg * n}; }
    bool operator==(const Score&) const = default;
};

// What each piece type is worth, in centipawns (100 = about one pawn),
// indexed by PieceType. These are tuned numbers (see psqt.cpp), so a pawn
// is not exactly 100. The king gets 0: it is always on the board, so it
// never changes who is ahead.
inline constexpr Score PIECE_VALUE[PIECE_TYPE_NB] = {
    {82, 94}, {337, 281}, {365, 297}, {477, 512}, {1025, 936}, {0, 0},
};

// ---------------------------------------------------------------------------
// Game phase: how far the game is from an endgame, counted from the pieces
// that are left. Pawns and kings don't count.
//   knight 1, bishop 1, rook 2, queen 4
// The starting position has 4x1 + 4x1 + 4x2 + 2x4 = 24. With only kings
// and pawns left, it is 0. (Promotions can push it above 24; evaluation
// treats anything above 24 as 24.)
// ---------------------------------------------------------------------------
inline constexpr int PHASE_WEIGHT[PIECE_TYPE_NB] = {0, 1, 1, 2, 4, 0};
inline constexpr int PHASE_MAX = 24;

// ---------------------------------------------------------------------------
// PSQT[piece][square]: the piece's value plus its bonus for standing on that
// square, all in one number, ready to add up.
//
// It is always from White's view: white pieces count plus, black pieces
// count minus. So adding up PSQT for every piece on the board gives
// "White's total minus Black's total" in one go.
//
// It is filled in while the program compiles (see psqt.cpp), so it is
// ready before main() starts.
// ---------------------------------------------------------------------------
using PieceSquareTable = std::array<std::array<Score, SQUARE_NB>, PIECE_NB>;
extern const PieceSquareTable PSQT;
