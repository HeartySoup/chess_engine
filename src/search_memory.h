#pragma once

// What the search has learned about moves, kept from one search to the next.
//
// The transposition table remembers positions. This remembers moves: "a
// knight to f6 tends to be a good answer here". The next move of a game starts
// from nearly the same position, so most of it is still true then. It lives in
// the transposition table object, which already goes along from search to
// search and is emptied for a new game.

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#include "types.h"

// The scores stay between -MAX_HISTORY and +MAX_HISTORY.
inline constexpr int MAX_HISTORY = 16384;
// The same for the corrections, which are in 1/16 centipawn.
inline constexpr int MAX_CORRECTION = 1024;
inline constexpr int CORRECTION_SIZE = 16384;  // entries per table, a power of two

struct SearchMemory {
    // For each side and each (from, to) pair, how well that quiet move has
    // done so far. Up when it causes a cutoff, down when it was tried and didn't.
    std::int16_t quiet[COLOR_NB][SQUARE_NB][SQUARE_NB];
    // How well a quiet move did as an answer to the move just before it, and
    // to our own move before that, as pieces and squares:
    //   after ...Nf6 (black knight to f6), e5 (white pawn to e5) tends to cut
    // Indexed [piece * 64 + to of the earlier move][piece][to of this one].
    // One table for both distances: a pair of moves means the same either way.
    std::int16_t continuation[PIECE_NB * SQUARE_NB][PIECE_NB][SQUARE_NB];
    // How well captures did: [piece that takes][square][type of what it takes].
    std::int16_t capture[PIECE_NB][SQUARE_NB][PIECE_TYPE_NB];
    // How far the evaluation was off, for each side to move, in positions with
    // the same pawns, the same white pieces, or the same black pieces.
    std::int16_t pawnCorrection[COLOR_NB][CORRECTION_SIZE];
    std::int16_t pieceCorrection[COLOR_NB][COLOR_NB][CORRECTION_SIZE];

    SearchMemory() { clear(); }
    void clear() { std::memset(this, 0, sizeof *this); }
};

// Moves a score towards +max (bonus > 0) or -max (bonus < 0). The closer it
// already is, the smaller the step, so scores never run away, and a move that
// stops working loses its high score quickly.
inline void nudge(std::int16_t& score, int bonus, int max = MAX_HISTORY) {
    bonus = std::clamp(bonus, -max, max);
    score = std::int16_t(score + bonus - score * std::abs(bonus) / max);
}
