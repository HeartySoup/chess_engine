#pragma once

#include <string>
#include <vector>

#include "board.h"
#include "move.h"

// ---------------------------------------------------------------------------
// The pawn structure. Strong players don't start from nothing in every game:
// they see "that's a French chain" or "an isolated pawn on d4", and with that
// they already know where the pieces usually go, which pawn attacks which, and
// what the other side will do. The pawns decide it, whatever the opening was.
//
// A structure is seen from the side that gives it its name, its owner: the one
// with the isolated pawn, with the pawns on d4 and e5, and so on. What is usual
// in it wasn't taken from books. It was counted in Stockfish's lines
// (tools/structure_check.cpp), next to other positions where the same move is
// just as possible: see structure_moves.inc.
// ---------------------------------------------------------------------------
struct Structure {
    enum Kind {
        ISOLANI,    // d4 without neighbors, and they have no d-pawn
        HANGING,    // c4 and d4 without neighbors
        CARLSBAD,   // d4 and e3 against d5 and c6
        FRENCH,     // d4 and e5 against d5 and e6
        INDIAN,     // e4 and d5 against e5 and d6
        MAROCZY,    // c4 and e4, the d-pawn traded for their c-pawn
        SMALL,      // e4 against d6 and e6, the d-pawn traded for their c-pawn
        HOLE,       // e4 against d6 and e5, the same trade: nobody guards d5
        DRAGON,     // e4 against d6, e7 and g6, the same trade
        BENONI,     // d5 against d6 and c5, the c-pawn traded for their e-pawn
        STONEWALL,  // d4, e3 and f4 against d5
        CARO,       // d4 against e6 and c6, the e-pawn traded for their d-pawn
        OPEN_E,     // d4 against d5, no e-pawns
        OPEN_D,     // e4 against e5, no d-pawns
        OPEN_C,     // d4 and e3 against d5 and e6, no c-pawns
        HALF_OPEN,  // e4 against d6, the d-pawn traded for their e-pawn
        ITALIAN,    // e4 and d3 against e5 and d6
        QUEENS,     // d4 and e3 against d5 and e6
        CENTER,     // d4 and e4, and no pawn of theirs next to them
        COUNT
    } kind;
    Color owner;
    bool same = false;     // both sides stand alike: it has no owner
    Bitboard squares = 0;  // the pawns that make it
};
const char* structure_name(Structure::Kind k);  // for the tools

// The structure on the board, if it's one of these: the most special one.
std::vector<Structure> structure_of(const Board& b);

// What there is to see, in a few words, with the squares of this board:
//   "Pawn chains: d4 and e5 against d5 and e6"
//   "your chain points to the kingside, Black's to the queenside"
std::string structure_title(const Structure& s, const Board& b, Color you);
std::string structure_detail(const Structure& s, const Board& b, Color you);

// Where a piece or a pawn of one side usually goes in this structure.
struct UsualMove {
    PieceType piece;
    Square to;
    int share = 0;    // in so many of 100 positions it goes there within six moves
    int elsewhere = 0;  // and in so many where the pawns stand differently
    std::string why;  // read off this board: "attacks the pawn on d4, which holds up the one on e5"
    Bitboard squares = 0;
    double times() const { return double(share) / double(elsewhere < 1 ? 1 : elsewhere); }
};
// Those that are still to come: the pawn can get there, the piece isn't there yet.
// The most typical first.
std::vector<UsualMove> usual_moves(const Board& b, const Structure& s, Color side);
// "a pawn on c5", "the queen on c2"
std::string usual_text(const UsualMove& u);
// Is this move of the side to move one of them?
const UsualMove* usual_move(const std::vector<UsualMove>& all, const Board& at, Move m);
