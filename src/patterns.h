#pragma once

#include <optional>
#include <string>
#include <vector>

#include "board.h"
#include "move.h"

// ---------------------------------------------------------------------------
// Patterns of the whole position, that no single piece shows: is the center
// locked or open, who has room to move and where do the pieces look, on which
// color do the pawns stand, and which color did they give up?
//
// These are facts, counted on the board, and each comes with the squares it's
// about. What strong play does because of them was measured, not taken from
// books: see tools/pattern_study.cpp and tools/pattern_proof.cpp.
// ---------------------------------------------------------------------------

struct Pattern {
    enum Kind {
        LOCKED,       // pawns of the center stand head to head
        OPEN,         // hardly any pawns in the center
        ROOM,         // one side's pieces can go to many more squares
        WING,         // more pieces look at the king's side than can defend it
        OWN_COLOR,    // the only bishop stands behind own pawns on its color
        BISHOP_COLOR, // the only bishop, with own pawns of the center on its color, but not shut in
        THEIR_BISHOP, // the other side's only bishop: half of the board it can never reach
        WEAK_COLOR,   // no pawn guards the squares of one color, and that bishop is gone
        SPACE,        // pawns far up on one wing
        COUNT
    } kind;
    Color good;             // who likes it (LOCKED, OPEN: nobody special, it's the side to move)
    bool both = false;      // it's about both sides
    double strength = 0;    // 1: just enough to tell
    std::string name;       // "Black's light-squared bishop is shut in"
    std::string detail;     // "its own pawns on d5 and e6 stand on light squares, too"
    Bitboard squares = 0;
    int wing = -1;          // 0 queenside, 1 center, 2 kingside: where it is, if that matters
    Bitboard color = 0;     // the squares of the color it's about
};
const char* pattern_name(Pattern::Kind k);

// What one of the next own moves does about a pattern.
struct PatternUse {
    enum How {
        WING_PAWN,    // the center is locked: a pawn goes forward on a wing
        BREAK,        // ... or attacks the locked pawns
        TO_CENTER,    // it's open: a piece goes there
        FREES,        // the shut-in bishop gets more squares, as an own pawn moves
        LEAVES,       // a pawn goes from the bishop's color to the other one
        OUTSIDE,      // ... or goes out in front of its pawns
        SHUTS,        // their shut-in bishop: one more of their pawns can't leave its color
        ENTERS,       // the squares nobody guards: a piece goes there
        AIMS,         // ... or looks at more of them
        OUT_OF_REACH, // their only bishop: a knight goes where it can never attack it
        IN_ITS_WAY,   // ... or a pawn closes its diagonal
        OPENS,        // space on a wing: a pawn there attacks a pawn
        HITS,         // their space: a pawn attacks it
        UNTANGLES,    // little room: the piece with the fewest squares gets some
        TRADES,       // ... or a piece is offered for trade
        COUNT
    } how = COUNT;
    int when = 0;     // which move of the line
    std::string text;  // goes on after the move: "attacks the pawn on b5"
};
const char* use_name(PatternUse::How h);

// All there are, the strongest first.
std::vector<Pattern> patterns_of(const Board& b);

// The first own move of the line (of the next two) that does something about it.
std::optional<PatternUse> use_of(const Board& start, const std::vector<Move>& line, const Pattern& p);

// Pawn moves with which `c` could attack a pawn of the center, next move or the
// one after: "f7-f6". That's how a locked center gets opened.
std::vector<Move> breaks_of(const Board& b, Color c);

// How open are the lines? It decides how much a piece that sleeps at home costs:
// about 16 centipawns with 15 pawns or more on the board, 28 with 13 or 14, and
// 52 with 11 or fewer (17,000 positions with nearly all pieces on the board).
enum class Lines { OPEN, BETWEEN, CLOSED };
Lines lines_of(const Board& b);

// The pieces of the other side that attack the king of `c` or the squares next to
// it. A piece more there is worth about 8 centipawns while three pawns stand in
// front of the king, and 35 when there's one or none; and an open file at the
// king costs 27 while the others still sleep, and 55 once they are all awake.
Bitboard aimed_at(const Board& b, Color c);

// The squares a side's pieces look at on each wing, without those guarded by
// pawns of the other side: from its own fourth rank on.
struct Reach { int squares[3] = {}, pieces[3] = {}; int all = 0; };
Reach reach_of(const Board& b, Color c);
