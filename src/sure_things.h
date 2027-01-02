#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "board.h"
#include "move.h"
#include "whole_plan.h"

// ---------------------------------------------------------------------------
// Sometimes there's no single plan: the engine's games go different ways. But they can still
// have something in common that isn't anybody's aim: a pawn that falls, the queens that come off,
// a king that loses its cover. That's what you can get ready for.
//
// Measured where there is no plan (477 of 962 positions): something to tell in 90, and what is
// told comes in at least half of Stockfish's games, too:
//
//   you take a certain pawn          35 of 42      the queens come off                22 of 25
//   the other side takes one         19 of 23      a king loses pawns in front of it  17 of 18
//   all together                     93 of 108 (86%; 22 of 27 in the 269 that came last)
//
// It has to come in all six long games and in the line that is told (in the games only: 43%
// of 7 files). Not what the first two moves do: that's on the board already. Nor a file that
// opens without a pawn being won: 15 of 26.
//
// And a file that opens with that pawn wants a rook: one side or the other has one there soon in 66% of
// Stockfish's games, against 31% for some other file. Which side it is can't be foreseen: the
// one that gets there in the line is right only half the time.
// ---------------------------------------------------------------------------
struct SureThing {
    Happening::Kind kind;
    bool opens = false;    // ... a file, maybe along with something else
    bool yours = true;     // you win the pawn, or their king loses its cover
    std::size_t when = 0;  // the move of the line that brings it
    std::string text;      // "you win the pawn on d4 (**24. Nxd4**)"
    Bitboard squares = 0;
};
// The soonest first. `line` starts where the games do. Only what comes from move `from` on.
std::vector<SureThing> sure_things(const WholePlan& w, const std::vector<Move>& line, std::size_t from = 2);
// "you win the pawn on c4, which opens the c-file (**21. Bxc4**) and the queens come off (**24. Qxd8**)"
std::string sure_text(const std::vector<SureThing>& all);
