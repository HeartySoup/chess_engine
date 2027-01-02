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
        PASSED_PAWN, SPACE, DEVELOPS, ESCAPE_SQUARE, ACTIVE_KING, MORE_ROOM,
        KING_SQUARE,       // about the square that a pawn takes from their king (king_danger.h)
        COUNT
    } kind;
    double weight;         // how much a player would care
    std::string text;      // goes on after the move: "attacks the knight on e4"
    Bitboard squares = 0;  // to show on the board
};
// `next`: how the game goes on after `m` (the other side's answer first), as
// far as that's known. `last`: the move before it, if there was one. The most
// important first.
std::vector<MoveFact> move_facts(const Board& before, Move m, const std::vector<Move>& next = {}, Move last = Move());

// What a quiet move changes that is easily missed. It's only counted, so it's
// true whenever it's told. And it's a reason: Stockfish's best quiet move has
// it more often than the other quiet moves of the same position (1581
// positions, tools/small_facts_check.cpp): CENTER 4.2 times as often, PRESSES
// 2.1, FACES and FREES 1.9, AT_KING and ROOM 1.8, GUARDS 1.6. In that order.
// STAKES (a pawn that covers squares in the center) came later: 2.4 times on 395
// other positions.
// Dropped, because that was chance: "moves before a pawn can chase it away"
// (1.0 among moves of the same piece) and "gets off the line of a rook" (1.0).
struct SmallFact {
    enum Kind { CENTER, STAKES, PRESSES, FACES, FREES, AT_KING, ROOM, GUARDS, COUNT } kind;
    std::string text;      // as in MoveFact
    Bitboard squares = 0;
};
std::vector<SmallFact> small_facts(const Board& before, Move m);

// What a piece does on a square that it's going to: "where it attacks the pawn
// on b2", "where no pawn can chase it away". Or nothing. (`now`:
// what is on the board already. `there`: when it has arrived.)
std::string arrival_text(const Board& now, const Board& there, Square s);

// What the side `by` wins (in centipawns) by starting to take on `s`, if both
// sides always take with their cheapest piece, and stop when it's bad for
// them. 0 if it's better not to. The pieces in `without` don't join in: pinned
// ones, or to see what depends on them.
int exchange(const Board& b, Square s, Color by, Bitboard without = 0);
// The same as it looks at first sight: a piece that is pinned to its king takes
// back, too. Where the two differ, something is protected only on paper.
int exchange_on_paper(const Board& b, Square s, Color by, Bitboard without = 0);
// The pieces and pawns of `c` that the other side could win at once that way.
Bitboard loose_pieces(const Board& b, Color c);
