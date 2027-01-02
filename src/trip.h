#pragma once

#include <optional>
#include <string>
#include <vector>

#include "board.h"
#include "move.h"

// ---------------------------------------------------------------------------
// A knight jumps to the middle, then back, then to the side: move by move that looks
// aimless. Seen as one trip it's a plan: it's on its way to a square where no pawn can ever
// chase it away.
//
// A trip is when the best line moves the same knight or bishop, with the best move and at
// least once more, without taking anything, to such a square, and leaves it there. Not every
// piece that moves twice has a goal: of all those, Stockfish's games bring only about 40% to
// the square where it ends up in the line. Nor are these much surer: most of its games get
// there in 6 of 17 positions. If it's a knight and all six of our own games do it, then in 4
// of 6. So that is told as the plan, and otherwise only as what the best line does.
// ---------------------------------------------------------------------------
struct Trip {
    Square from = NO_SQUARE, to = NO_SQUARE;
    std::vector<std::size_t> steps;  // which moves of the line
    std::vector<Move> moves;         // those
};
std::optional<Trip> trip_of(const Board& start, const std::vector<Move>& line);
// In how many of these games does that piece get there, too?
int trips_in(const Trip& t, const std::vector<std::vector<Move>>& games);

// The moves after the first one: "**24. Nd3** and **27. Nc5**".
std::string steps_text(const Board& start, const std::vector<Move>& line, const Trip& t);
// What it has there: "no pawn of Black's can ever chase it away, and it attacks the pawn on a6".
std::string arrived_text(const Board& start, const std::vector<Move>& line, const Trip& t);
