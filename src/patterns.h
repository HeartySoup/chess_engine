#pragma once

#include <optional>
#include <string>
#include <vector>

#include "board.h"
#include "move.h"

// ---------------------------------------------------------------------------
// Patterns of the whole position, that no single piece shows: is the center
// locked, on which color do the pawns stand, and what can the only bishop never
// reach?
//
// These are facts, counted on the board, and each comes with the squares it's
// about. What the best move does because of them is only said where that was
// proven: the pattern was taken off the board, Stockfish looked again, and the
// move had to stay the best one clearly less often than after another change of
// the same size (tools/pattern_proof.cpp, `uses`; share of positions):
//
//   the move ...                               pattern gone   other change   positions
//   pushes a wing pawn, the center is locked        21%            34%          314
//   attacks a locked pawn                           16%            38%          172
//   makes way for the shut-in bishop                17%            49%           49
//   takes a pawn off the bishop's color             11%            45%          179
//   puts a knight where their bishop can't go       24%            48%          275
//
// On 1,900 games that were never used before: 19/33, 27/49, 23/50, 16/47 and
// 23/51% (59, 24, 8, 29 and 51 positions), so the same picture.
//
// Ten others didn't pass and aren't said: a piece to an open center, a piece on
// a weak square or one that looks at some, a pawn in their bishop's way, pawns
// where one side has space, trades with little room, and so on.
// ---------------------------------------------------------------------------

struct Pattern {
    enum Kind {
        LOCKED,       // pawns of the center stand head to head
        OWN_COLOR,    // the only bishop stands behind own pawns on its color
        BISHOP_COLOR, // the only bishop, with own pawns of the center on its color, but not shut in
        THEIR_BISHOP, // the other side's only bishop: half of the board it can never reach
        COUNT
    } kind;
    Color good;             // who likes it (LOCKED: nobody special, it's the side to move)
    bool both = false;      // it's about both sides
    double strength = 0;    // 1: just enough to tell
    std::string name;       // "Black's light-squared bishop is shut in"
    std::string detail;     // "its own pawns on d5 and e6 stand on light squares, too"
    Bitboard squares = 0;
    Bitboard color = 0;     // the squares of the color it's about
};
const char* pattern_name(Pattern::Kind k);

// What a move does about a pattern.
struct PatternUse {
    enum How {
        WING_PAWN,    // the center is locked: a pawn goes forward on a wing
        BREAK,        // ... or attacks the locked pawns
        FREES,        // the shut-in bishop gets more squares, as an own pawn moves
        LEAVES,       // a pawn goes from the bishop's color to the other one
        OUT_OF_REACH, // their only bishop: a knight goes where it can never attack it
        COUNT
    } how = COUNT;
    std::string text;  // goes on after the move: "attacks the pawn on b5"
};
const char* use_name(PatternUse::How h);

// All there are, the strongest first.
std::vector<Pattern> patterns_of(const Board& b);

// What this move does about it, if anything.
std::optional<PatternUse> use_of(const Board& b, Move m, const Pattern& p);

// Pawn moves with which `c` could attack a pawn of the center, next move or the
// one after: "f7-f6". That's how a locked center gets opened.
std::vector<Move> breaks_of(const Board& b, Color c);

// How open are the lines? It decides how much a piece that sleeps at home costs:
// about 16 centipawns with 15 pawns or more on the board, 28 with 13 or 14, and
// 52 with 11 or fewer (17,000 positions with nearly all pieces on the board). And
// putting a sleeping knight or bishop on a better square wins 42 when it's open,
// 27 in between and 15 when it's closed (pattern_proof, `scores`).
enum class Lines { OPEN, BETWEEN, CLOSED };
Lines lines_of(const Board& b);

// The pieces of the other side that attack the king of `c` or the squares next to
// it. A piece more there is worth about 8 centipawns while three pawns stand in
// front of the king, and 35 when there's one or none; and an open file at the
// king costs 27 while the others still sleep, and 55 once they are all awake.
// Proven by changing the board: taking a pawn away from in front of the king costs
// 70 with two attackers or more, 58 with one and 32 with none.
Bitboard aimed_at(const Board& b, Color c);
