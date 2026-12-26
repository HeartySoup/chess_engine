#pragma once

#include <string>
#include <vector>

#include "board.h"

// ---------------------------------------------------------------------------
// Who has what? A strong player who explains a position starts with this: one
// side has the two bishops, the other a weak pawn on d6. This file reads such
// facts off the board, as whole sentences, and says how much each counts.
//
// The weight is in centipawns. It comes from the evaluation's own numbers
// where it has one for it (they are tuned on games), and else from a guess in
// the same size. It's only used to put them in order, and to leave out what
// hardly matters.
// ---------------------------------------------------------------------------
struct PositionFact {
    enum Kind {
        MATERIAL, BISHOP_PAIR, PASSED_PAWN, WEAK_PAWNS, KING, ACTIVITY, STUCK_PIECE, SPACE, DEVELOPMENT, OUTPOST, OPEN_FILE, SEVENTH_RANK, COUNT
    } kind;
    Color good;            // for whom it's good
    double weight = 0;
    std::string text;      // "Black's pawn on d6 is weak: no other pawn can protect it"
    Bitboard squares = 0;  // to show on the board
};
// All of both sides, those that count most first.
std::vector<PositionFact> position_facts(const Board& b);
// Those that are there at the end but weren't at the start: what a line of play changed.
std::vector<PositionFact> new_facts(const Board& from, const Board& to);
