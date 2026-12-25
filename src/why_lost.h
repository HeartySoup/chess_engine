#pragma once

#include <optional>
#include <string>
#include <vector>

#include "board.h"
#include "move.h"
#include "plan.h"

// ---------------------------------------------------------------------------
// Why did a mistake lose something? "This loses a knight" says what happened.
// This file looks for what the move had to do with it.
//
// The main question is what would have happened if the player had passed. If
// the piece is lost then too, the threat was there already, and the mistake was
// to do nothing about it. If not, it's the move itself: then it's one of the
// few things that a move changes on the board: it put the piece where it can
// be taken, it left a piece it was protecting, it got in the way of a
// protector, or it opened a line.
//
// The things on the board are facts. That one of them is the reason is only
// said if passing would have lost nothing at all, and nothing else that the
// move changed could explain it. And only if the piece is lost soon: what
// happens much later has more to do with the moves in between.
//
// So about half of the losses get a cause (108 of 236). Of those Stockfish
// agrees with 90%, on games that nothing here was chosen on. Without the last
// two rules it was 71%, on 800 other games.
// ---------------------------------------------------------------------------
struct LossCause {
    enum Kind {
        IGNORED,       // the threat was there before the move
        STILL_LOST,    // ... against the piece that moved, and it's no safer now
        TOOK_GUARDED,  // the piece took something that was protected
        CAN_BE_TAKEN,  // the piece moved to where it can be taken at once
        NOT_SAFE,      // ... or to where it can be won in a few moves
        LEFT_GUARD,    // the moved piece was protecting it
        BLOCKED_GUARD, // the moved piece now stands between it and its protector
        OPENED_LINE,   // the moved piece was standing in the way of an attack
        LEFT_SQUARE,   // the moved piece kept the other side's piece out of a square
        OPENED_WAY,    // ... or stood in its way to one
        COUNT
    } kind;
    Square piece = NO_SQUARE;    // what is lost: where it stands after the mistake
    Square other = NO_SQUARE;    // the protector that is blocked, or the attacker that isn't any more, or the square
    std::string text;            // "The pawn on g2 was protecting the knight on f3."
};

// `answer`: from after the mistake until the loss is final (PlainLoss::line).
// `passes`: how the game goes on if the player passes, played out a few times.
// Empty if that can't be told (the player was in check): then only what is
// lost at once has a cause.
std::optional<LossCause> why_lost(const Board& before, Move played, const std::vector<Move>& answer, const std::vector<std::vector<Move>>& passes);

// Why does the answer only work after the move? It left the square that the
// answer goes to unguarded, or it was in the way. (Only what's on the board:
// that passing would have kept the answer from working must be known.)
std::optional<LossCause> why_possible(const Board& before, Move played, Move answer);

// What is lost in a line, where the winning side's first move is line[first]:
// the best piece in the first trade from which on that side stays ahead. (The
// moves before `first` count too: taking back isn't winning anything.) Where it
// stands before line[first], or NO_SQUARE if nothing is lost, or only a pawn
// gets through.
Square lost_piece(const Board& start, const std::vector<Move>& line, int first);
// Is the piece on `s` taken in this line, wherever it goes?
bool is_taken(const Board& start, const std::vector<Move>& line, Square s);
// What the line does to win something, if it has a name: "8... Bg4 pins the
// knight on f3 to the queen." `line` starts with the winning side's move, and
// `last` is the move before it. Empty if there's nothing to name.
std::string how_won(const Board& before, Move last, const std::vector<Move>& line);
// Why could the best move win something? The first thing it takes: "Nothing
// protects the pawn on e5." Empty if it takes nothing, or that isn't why.
std::string why_free(const Board& before, const std::vector<Move>& line);
// `before` with the other side to move.
Board passed_position(const Board& before);
