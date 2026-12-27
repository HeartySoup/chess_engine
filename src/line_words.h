#pragma once

#include <string>
#include <vector>

#include "board.h"
#include "move_facts.h"
#include "plan.h"

// ---------------------------------------------------------------------------
// Small helpers for whatever explains a line of moves (commentary.h, recap.h):
// playing it, passing, and saying what a move does.
// ---------------------------------------------------------------------------

// `b` with the other side to move, as if a move had been made: so the moves
// after it have the right numbers.
Board pass_from(const Board& b);

double points(LineScore s);     // 0 to 1, as points_for_score, also for a mate
LineScore flipped(LineScore s);  // from the other side's view

bool is_legal(const Board& b, Move m);
bool is_over(const Board& b);
Board played(const Board& b, const std::vector<Move>& moves);
std::vector<Move> joined(Move first, const std::vector<Move>& rest);
std::vector<Move> from(const std::vector<Move>& line, std::size_t i);  // the moves from i on

std::string pawns_text(int cp);  // "about 0.6 pawns"
// The facts worth telling, joined: "attacks the bishop on e3 and gives check".
std::string facts_text(const std::vector<MoveFact>& facts, double least, std::size_t most, Bitboard* squares = nullptr);
// To go on with after "which": without another "which" inside.
std::string short_clause(std::string text);
// What a move does that starts a line: what it wins, if it wins something, or
// else what it does on the board.
std::string purpose_text(const Board& b, const std::vector<Move>& moves, double least, Bitboard* squares = nullptr);
