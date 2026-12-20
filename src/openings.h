#pragma once

#include <random>
#include <string>

#include "board.h"
#include "move.h"

// ---------------------------------------------------------------------------
// The names of the openings, like "Sicilian Defence: Najdorf Variation".
//
// The list (in openings.cpp) has the moves of each opening. They are played
// once, and the names stored by the position they lead to, not by the moves.
// So 1. c4 e6 2. d4 d5 is a Queen's Gambit Declined too: the same position,
// reached in another order.
// ---------------------------------------------------------------------------

// The name of exactly this position, or "" if it has none.
std::string opening_at(const Board& board);

// The name of the opening this game began with: the last position in it that
// has a name. Uses the moves the board remembers. "" if there is none.
std::string opening_of_game(const Board& board);

// A move some opening in the list goes on with here, for a computer opponent
// that doesn't always play the same. The more openings go through a move, the
// more often it's picked, so usually it's a main line. The null move if the
// list doesn't go on from here.
Move opening_move(const Board& board, std::mt19937& random);
