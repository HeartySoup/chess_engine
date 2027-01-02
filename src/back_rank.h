#pragma once

#include <optional>
#include <string>
#include <vector>

#include "board.h"
#include "move.h"

// ---------------------------------------------------------------------------
// The back rank: a castled king behind pawns that never moved is safe from the front and
// helpless from the side. One rook that gets through gives mate. Every strong player has an
// eye on that, and many tactics only work because of it, so a tactic that is told without it
// sounds like magic.
//
// But only then. Most kings that can't step forward are in no danger from that: in 146
// positions of games never used before, Stockfish was asked what it's worth if that king gets
// a way out for free. It's no help at all (46 centipawns worse on average: the pawn is missed
// where it stood), while any other small pawn step helps by 31. Not with open files either,
// nor with a rook that already looks there. So the word is only said when something hangs on
// it: a piece that can't move because of it, or a tactic that works because of it.
// ---------------------------------------------------------------------------

// The king of `side` stands on its back rank and has no way off it: its own pieces stand in
// front of it, or the squares are covered. Nothing if the other side has no rook or queen
// that could use it.
struct BackRank {
    Color side = WHITE;
    Square king = NO_SQUARE;
    Bitboard wall = 0;    // its own pieces in front of it
    Bitboard guards = 0;  // its rooks and queens that stand on the rank
};
std::optional<BackRank> back_rank(const Board& b, Color side);
// "its own pawns on f7, g7 and h7 stand in front of it", "it has no way off it: ..."
std::string wall_text(const Board& b, const BackRank& r);

// Mate by nothing but checks, in at most so many moves. The moves, if they answer so that it
// takes longest. Empty if there is none.
std::vector<Move> mate_by_checks(const Board& b, int moves);

// A piece of the side to move that can't move at all, since each move of it lets the other
// side give mate by checks: it shuts a line, or guards a square.
struct Tied {
    Square piece = NO_SQUARE;
    Move check;             // the first move of that mate, the one that comes most often
    bool mate = false;      // it is mate at once
    bool shuts = false;     // it stands in the way of that very move
    bool backRank = false;  // the mate comes along the back rank
    Bitboard squares = 0;
};
std::optional<Tied> tied(const Board& b, Square piece);
// "it can't move: it shuts the d-file, and without it **Rd8+** would lead to mate on the back
// rank". The move has no number, since it's what would happen.
std::string tied_text(const Board& b, const Tied& t);

// The pieces that have to stay where they are because of it, whoever is to move.
std::vector<Tied> tied_to_back_rank(const Board& b, const BackRank& r);
