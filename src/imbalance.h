#pragma once

#include <array>
#include <optional>
#include <string>
#include <vector>

#include "board.h"
#include "types.h"

// ---------------------------------------------------------------------------
// Why is White better? Or why is it equal, though Black is a pawn up?
//
// A strong player answers by adding up the imbalances: everything that one
// side has and the other hasn't. This file does the same. Each imbalance gets
// a worth, and together they come to about the engine's score, so it can be
// said which of them make up the score, and what makes up for what.
//
// The worths aren't guesses: they were fitted to Stockfish's scores of calm
// positions from games between people (tools/imbalance_fit.cpp). On games that
// weren't used for the fit they account for 77% of the score, and name the right
// side in 92% (material alone: 68% and 68%).
// ---------------------------------------------------------------------------

// What is counted, for one side. (One number each; most have a different worth
// in the middlegame than in the endgame.)
namespace terms {
enum Term {
    PAWNS, KNIGHTS, BISHOPS, ROOKS, QUEENS,
    PAIR,           // bishops of both colors
    LONE_BISHOP,    // a bishop of a color on which the other side has none
    COLOR_HOLES,    // ... and how many squares of that color no enemy pawn can guard
    BISHOP_WINGS,   // bishops while there are pawns on both wings
    BISHOP_FIXED, KNIGHT_FIXED,  // the same piece, times own pawns that stand head to head with an enemy pawn
    BAD_BISHOP,     // own blocked pawns on the color of the own bishop
    ROOK_OPEN, ROOK_HALF, ROOK_ROOM,  // (room: squares it can go to, more or less than usual)
    MINOR_ROOM, QUEEN_ROOM,
    KNIGHT_OUTPOST, BISHOP_OUTPOST,
    PASSED, PASSED_FAR, PASSED_GUARDED, PASSED_BLOCKED, PASSED_OUTSIDE,
    WEAK_PAWN, WEAK_ON_FILE, DOUBLED, ISOLATED, ISLANDS,
    SPACE,
    DEVELOPED, CASTLED,
    KING_MIDDLE, KING_BARE, KING_ACTIVE,
    KING_DANGER,    // everything else that the others do to it (king_danger.h), in tens of centipawns
    TO_MOVE,
    COUNT
};
}
using Terms = std::array<double, terms::COUNT>;
Terms terms_of(const Board& b, Color c);
const char* term_name(int term);

struct Imbalance {
    enum Kind { MATERIAL, BISHOP_PAIR, LONE_BISHOP, BAD_BISHOP, BETTER_ROOKS, BETTER_MINORS, BETTER_QUEEN, PASSED_PAWN, PAWNS, SPACE, DEVELOPMENT, KING, ACTIVE_KING, COUNT } kind;
    Color good = WHITE;     // for whom it's good
    double worth = 0;       // in centipawns, on the engine's scale
    std::string name;       // "White's better rooks", to go into a sentence
    std::string detail;     // what can be seen on the board of it: "the rook on d1 has the open d-file"
    Bitboard squares = 0;   // to show on the board
    Bitboard color = 0;     // LONE_BISHOP: all squares of that color
    bool many = false;      // the name is plural: "White's better rooks weigh more"
};
// From how many centipawns on it is worth telling. (One piece more in play is worth 15 at
// most, now that what it does for the kings is counted there, and that is always told.)
constexpr double told_from(Imbalance::Kind k) { return k == Imbalance::DEVELOPMENT ? 13 : 15; }
const char* imbalance_name(Imbalance::Kind k);     // for the tools
const char* imbalance_advice(Imbalance::Kind k);   // how to make use of it, in general

struct Balance {
    std::vector<Imbalance> all;  // those that count, what's worth most first
    double sum = 0;              // of everything, also what is too small to tell: for White, in centipawns
};
Balance balance_of(const Board& b);

// Whose king is in more danger was counted on the board. If our engine has looked at it
// without the queens, that decides: takes the row about the king out, or puts the right
// one in (safer_king in king_danger.h). `queens`: what it is worth to White that they are
// on, in points.
void judge_kings(Balance& balance, const Board& b, std::optional<double> queens);
