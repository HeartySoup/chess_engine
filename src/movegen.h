#pragma once

#include "board.h"
#include "move.h"

// A list of moves.
//
// It's a fixed-size array rather than a std::vector because the search will
// build one of these in every position it visits, millions of times per
// second, and a plain array never has to ask the system for memory.
// No chess position has more than 218 legal moves, so 256 is always enough.
struct MoveList {
    Move moves[256];
    int count = 0;

    void add(Move m) { moves[count++] = m; }
    int size() const { return count; }

    // These two make  for (Move m : list) { ... }  work.
    const Move* begin() const { return moves; }
    const Move* end() const { return moves + count; }
};

// Adds every pseudo-legal move for the side to move to `list`.
//
// "Pseudo-legal" means each move follows the rules for how that piece
// moves, but some may leave your own king in check: moving a pinned piece,
// or the king stepping onto an attacked square.
//
// Castling is the exception and is checked fully here, because "you can't
// castle out of or through check" can't be seen from the position after
// the move.
void generate_pseudo_legal_moves(const Board& board, MoveList& list);

// Adds only the legal moves: the pseudo-legal ones that don't leave your own
// king in check. Instead of trying each move on the board, it works out once
// which pieces are pinned and what (if anything) is giving check, and then
// judges each move with a few bitboard tests.
void generate_legal_moves(const Board& board, MoveList& list);

// Only the legal captures and queen promotions, in the same order as above.
// For quiescence search, which needs nothing else: most moves are quiet, so
// not making them at all saves a lot of work.
void generate_legal_noisy_moves(const Board& board, MoveList& list);
