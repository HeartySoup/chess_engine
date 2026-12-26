#pragma once

#include <string>
#include <vector>

#include "board.h"
#include "board_labels.h"
#include "move.h"

// ---------------------------------------------------------------------------
// What does the plan do about a label? "The pawn on d6 is weak" is only half
// of the story. The other half is "so 17. Nd4 attacks it": the cause, and what
// follows from it.
//
// The line of the plan is played through, and each move is asked what it does
// to the labelled piece or square: takes it, attacks it, gets it away, goes
// there... The first move that does something is told. All of it is read off
// the board, so it's true; which moves are played is up to the engine.
//
// Is it the right thing to do? In 297 positions from unused games Stockfish did
// the same about the label in 77% of the cases when it's the best move that does
// it, and in 38% when it's the next one. (There are often several good ways.)
// With labels that the plan does nothing about, it did something in 7%.
// (tools/link_check)
// ---------------------------------------------------------------------------
struct LabelLink {
    enum Kind {
        NONE,
        TAKES,     // the piece is taken
        USES,      // a move that only works because of it (a pin, a job too many)
        ATTACKS,   // it's attacked once more
        BLOCKS,    // a passed pawn is stopped
        GOES,      // a piece goes to the square
        MOVES,     // the labelled piece itself moves
        HELPS,     // it's protected, or has one trouble less
        WAITS,     // nothing is done about it, and that has a reason
        COUNT
    } kind = NONE;
    std::string text;         // "17. Nd4 attacks it." Or empty
    int when = -1;            // 0: the best move does it, 1: the next own one...
    std::vector<Move> moves;  // to show on the board
};
// Own moves that are looked at: the best one and the next. What comes later in
// a line is a guess: on the games this was made with, Stockfish did the same in
// 80% for the best move, 59% for the next one, and 33% for the two after that.
constexpr int LINK_MOVES = 2, LINK_FAR = 4;

// `line`: from `start` on, `side` to move first. `label` is one of `start`.
LabelLink link_label(const Board& start, Color side, const std::vector<Move>& line, const BoardLabel& label, int moves = LINK_MOVES);
const char* link_name(LabelLink::Kind k);  // for the tools
