#pragma once

#include <optional>
#include <string>
#include <vector>

#include "board.h"
#include "types.h"

// ---------------------------------------------------------------------------
// A position set up by hand, piece by piece, as in the app's position editor.
//
// While you set one up, the pieces can be anywhere: no kings yet, three
// kings, a pawn on the last rank. A Board can't hold such a thing (set_fen
// refuses it, because the engine would crash on it), so the editor works on
// a Setup instead: just what stands where and the few things a FEN says
// besides. setup_problem() says what is still wrong with it, and once
// nothing is, setup_fen() gives a FEN that Board::set_fen takes.
// ---------------------------------------------------------------------------
struct Setup {
    Piece squares[SQUARE_NB];      // what stands on each square, NO_PIECE if nothing
    Color sideToMove = WHITE;
    int castling = NO_CASTLING;    // CastlingRight flags; only those castling_possible() allows count
    Square epSquare = NO_SQUARE;   // only counts if en_passant_squares() has it

    Setup();  // an empty board, White to move
};

// The position on this board (the counters for the 50-move rule and the move
// number are left behind: a set-up position starts at move 1).
Setup setup_of(const Board& board);

// Reads a FEN, but only its shape: eight ranks of pieces, w or b, and so on.
// Whether the position could happen in a game doesn't matter here. Unlike
// Board::set_fen, the pieces alone are enough ("8/8/4k3/8/8/4K3/8/8"): then
// it is White's move, with no castling and no en passant. Nothing if it
// can't be read.
std::optional<Setup> read_setup(const std::string& fen);

// The FEN of it: castling rights and the en passant square only where they
// are possible, and the counters "0 1".
std::string setup_fen(const Setup& setup);

// The castling rights this position can have: those whose king and rook
// still stand where they started. (Whether they have moved and come back,
// nobody can tell from the position; that's what the rights in a FEN say.)
int castling_possible(const Setup& setup);

// The squares an en passant capture could go to now. That's only after the
// other side's pawn moved two squares: so it stands on its fourth rank, the
// two squares it passed are empty, and a pawn of the side to move stands
// next to it, ready to take.
std::vector<Square> en_passant_squares(const Setup& setup);

// What makes this a position that no game of chess can reach, as a sentence
// for the user ("White has no king"). Empty if there is nothing wrong.
// Checked, in this order:
//   - one king of each color, and the two not next to each other
//   - no pawn on the first or last rank
//   - at most 8 pawns and 16 pieces per side, and no more queens, rooks,
//     bishops and knights than promotions of the missing pawns can explain
//   - the side that just moved isn't in check (they would have had to leave
//     their king attacked)
//   - the side to move is in check from at most two pieces, and from two only
//     if one of them is a bishop, rook or queen: a single move can give check
//     with the piece that moves and with one that it uncovers, but only a
//     long-range piece can be uncovered
std::string setup_problem(const Setup& setup);
