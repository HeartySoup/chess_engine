#pragma once

#include <string>

#include "board.h"
#include "psqt.h"

// How good the position is for the side to move, in centipawns (100 = about
// one pawn). Positive means the side to move is better.
//
// This is the number search will use. It doesn't look ahead at all; it only
// judges the position as it stands. Finding tactics is search's job.
int evaluate(const Board& board);

// Blends a middlegame/endgame score into one number by game phase:
//   phase 24 (everything on the board) -> the middlegame number
//   phase 0  (only kings and pawns)    -> the endgame number
//   in between                         -> a mix in proportion
int taper(Score s, int phase);

// --- For tests and for people ---

// The same totals the board keeps as it goes (Board::psq_score and
// Board::game_phase), but added up from scratch, piece by piece. Slower, but
// obviously right, so tests can check the running totals against them.
Score psq_from_scratch(const Board& board);
int phase_from_scratch(const Board& board);

// The `eval` command: what the score is made of.
std::string eval_breakdown(const Board& board);

// The `eval board` command: the board, with each piece's square bonus.
std::string eval_board(const Board& board);
