#pragma once

#include <string>
#include <vector>

#include "board.h"
#include "move.h"

// Reading and writing moves as text.
//
// Two notations are used:
//   - SAN (standard algebraic notation): what people, books, websites and
//     PGN files use.  e4  Nf3  exd5  O-O  e8=Q  Nbd2  Qxf7#
//   - UCI: what chess GUIs send to engines. Just the from and to squares,
//     plus the promotion piece.  e2e4  g1f3  e1g1  e7e8q

// Writes a legal move in SAN. It needs the board to see whether another
// piece of the same kind could reach the same square (then the move must say
// which one: Nbd2), and whether the move gives check (+) or checkmate (#).
// To find that out it plays the move and takes it back, so the board ends
// up unchanged.
std::string to_san(Board& board, Move m);

// A series of moves played from `board`, written like a scoresheet:
// "1. e4 e5 2. Nf3", or "3... Nf6 4. O-O" if Black moves first.
// Each move needs the position it is played in, so this works on a copy of
// the board (it's passed by value) and plays the moves on the copy one by
// one. Returns "" for no moves.
std::string line_to_san(Board board, const std::vector<Move>& moves);

// Reads a move written in SAN and finds the legal move it means.
// It's forgiving about common variations: + # ! ? are ignored, 0-0 means
// O-O, and the = in promotions and the x in captures are optional.
// Returns the null move if no legal move matches, or if more than one does;
// `error` then explains which.
Move parse_san(const Board& board, const std::string& text, std::string& error);

// Reads a move written in UCI form. Returns the null move if it isn't legal here.
Move parse_uci(const Board& board, const std::string& text);

// Reads a move in either notation: UCI first, then SAN.
Move parse_move(const Board& board, const std::string& text, std::string& error);
