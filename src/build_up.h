#pragma once

#include <string>
#include <vector>

#include "board.h"
#include "move.h"

// ---------------------------------------------------------------------------
// How a longer plan comes about: "Get a rook to the seventh rank. 24. Rb7 is the
// move for it" leaves open what the moves before it are good for, and why it
// isn't played at once. Both can be read off the board, move by move.
// ---------------------------------------------------------------------------
struct BuildUp {
    // "**18. Bxc8** takes the bishop that covers b7, and **20. Reb1** covers b7."
    std::string steps;
    std::vector<Move> moves;  // those
    Bitboard squares = 0;
    // "Now the bishop on c8 covers b7: after **17. Rb7** it could take the rook."
    std::string wait;
    Bitboard waitSquares = 0;
    // If it's against a pawn: how it stands with it at the end of `steps`.
    // "Then it's attacked twice and protected once."
    std::string count;
};
// `goal`: which move of the line is what the plan is about. At least 2.
BuildUp build_up(const Board& start, const std::vector<Move>& line, std::size_t goal);
// The same for pressure on the pawn on `target`.
BuildUp pressure_on(const Board& start, const std::vector<Move>& line, Square target);
