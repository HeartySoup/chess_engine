#pragma once

#include <string>
#include <vector>

#include "board.h"
#include "explain.h"
#include "move.h"

// ---------------------------------------------------------------------------
// Sacrifices: a move after which a piece can be taken for less than it's
// worth. To say "it takes the pawn on h6" about such a move hides the point.
// So this says what it costs, and what is bought with it:
//
//   MATE    whoever takes gets mated
//   BACK    the material comes back a few moves later, or more than that
//   KING    the king loses its pawns, or has to come out, and pieces are near
//   OTHER   something else: a passed pawn, or pieces that do much more
//
// All of it is read off the board after the moves of the line. If nothing can
// be seen there, `reason` is empty, and nothing should be claimed.
//
// Checked with Stockfish on sacrifices from games between people
// (tools/sacrifice_check): MATE was right in 79 of 79, BACK in 147 of 149. KING
// is rare. With the pawns put back in front of the king, and others gone for
// them, the sacrifice was worth much less in 4 of 5 new cases (and in 3 of 4 of
// those the rule was made with): so that is mostly the reason, but it's few.
// ---------------------------------------------------------------------------

// Does the move leave something behind to be taken for clearly less?
bool gives_up(const Board& b, Move m);
// The legal moves that take on that square, the cheapest piece first.
std::vector<Move> takers(const Board& b, Square at);

struct Sacrifice {
    enum Why { MATE, BACK, KING, OTHER } why = OTHER;
    std::string price;        // "a bishop for two pawns"
    std::string reason;       // sentences; moves stand between two stars
    std::string lesson;       // the idea behind it, in general: one or two sentences
    Bitboard squares = 0;     // to show on the board
};
// `line`: the sacrifice, the move that takes, and how it goes on. `score`: after
// that, for the side that gave the material.
Sacrifice sacrifice_of(const Board& b, const std::vector<Move>& line, LineScore score);

// What a line wins that isn't won at once, with the moves that lead there:
// "**20... Kxg7 21. Qg5+**". Empty if that takes too long to follow.
std::string route_text(const Board& b, const std::vector<Move>& line);
