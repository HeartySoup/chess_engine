#pragma once

#include <string>
#include <vector>

#include "board.h"
#include "move.h"

// ---------------------------------------------------------------------------
// What does a move do? "Attacks the knight on e4", "opens the diagonal of the
// bishop on c1", "makes room for the queen to go to d2". All of it is read off
// the board, before and after the move; the engine isn't asked.
//
// A move changes many small things, and most don't matter. So what is only
// useful for a later move (making room, supporting a pawn) is told only if
// that move really comes, in the engine's line.
// ---------------------------------------------------------------------------
struct MoveFact {
    enum Kind {
        MATE, CHECK, TAKES_BACK, WINS, TAKES, TRADES, PROMOTES, ATTACKS, SAVES, PROTECTS, PINS, UNPINS,
        CASTLES, OPENS, CONNECTS, BLOCKS, KEEPS_OUT, HOLDS_BACK, CHALLENGES, MAKES_ROOM, SUPPORTS, ON_ITS_WAY, OPEN_FILE, OUTPOST, OFFERS_TRADE,
        PASSED_PAWN, SPACE, DEVELOPS, ESCAPE_SQUARE, ACTIVE_KING, MORE_ROOM, COUNT
    } kind;
    double weight;         // how much a player would care
    std::string text;      // goes on after the move: "attacks the knight on e4"
    Bitboard squares = 0;  // to show on the board
};
// `next`: how the game goes on after `m` (the other side's answer first), as
// far as that's known. `last`: the move before it, if there was one. The most
// important first.
std::vector<MoveFact> move_facts(const Board& before, Move m, const std::vector<Move>& next = {}, Move last = Move());

// What the side `by` wins (in centipawns) by starting to take on `s`, if both
// sides always take with their cheapest piece, and stop when it's bad for
// them. 0 if it's better not to. The pieces in `without` don't join in: pinned
// ones, or to see what depends on them.
int exchange(const Board& b, Square s, Color by, Bitboard without = 0);
// The pieces and pawns of `c` that the other side could win at once that way.
Bitboard loose_pieces(const Board& b, Color c);
