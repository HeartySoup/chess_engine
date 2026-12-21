#pragma once

#include <optional>
#include <vector>

#include "board.h"
#include "move.h"

// ---------------------------------------------------------------------------
// Explaining a move with the tactic detector (tactics.h): what the opponent
// could do after a mistake, and what the better move would have done.
//
// Both are made to look like a Lichess puzzle, because that's what the
// detector was measured on: a position, one move by the side that is about
// to lose something (the mistake, or the opponent's move before ours), and
// then the winning line.
//
// Where the winning line ends matters. An engine's line goes on after the
// win is in hand (trading down, picking up a pawn), and those moves would add
// patterns that have nothing to do with it. Lichess's puzzles end where the
// winning side stops having one clearly best move, so WinningLine builds the
// line the same way, asking an engine about each position on the way.
// ---------------------------------------------------------------------------

// A score from the side to move's view: centipawns, or a mate (mateIn moves;
// negative: it gets mated).
struct LineScore {
    int cp = 0;
    int mateIn = 0;  // 0: no mate
};

// How likely the side to move is to win, from -1 to 1 (Lichess's formula).
double win_chances(LineScore s);

// Is the best move the only one that wins: does the second best (if there is
// one) give up most of it?
bool is_only_move(LineScore best, const std::optional<LineScore>& second);

// Builds the winning line one move at a time. The engine is asked about each
// position where the attacker is to move, for its two best moves:
//
//   WinningLine w(start, {mistake});
//   while (!w.done()) {
//       ...search w.position() with 2 lines...
//       w.answer(bestLine, bestScore, secondScore);
//   }
//   w.line()  // {mistake, reply, answer, ...}
//
// The engine can be anything: the app's engine program, or the search
// itself in a tool.
class WinningLine {
public:
    // `before`: the moves from `start` before the attacker's first (the
    // mistake). Nothing to do if the game is over after them.
    WinningLine(const Board& start, std::vector<Move> before);

    bool done() const { return finished; }
    // Where the engine should look next (the attacker is to move there).
    const Board& position() const { return now; }
    // What it found: its best line from position() (the attacker's move, then
    // the defender's best answer, ...), its score and the second best move's
    // score (nothing if there was only one legal move).
    void answer(const std::vector<Move>& bestLine, LineScore best, const std::optional<LineScore>& second);
    // The moves before the attacker's first, then the winning line: it ends
    // with the attacker's move. Just the moves before, if no move stood out.
    std::vector<Move> line() const;
    int attacker_moves() const;  // in line()

private:
    Board start, now;
    std::vector<Move> moves;     // all moves so far, from start
    std::vector<bool> forced;    // for each attacker move kept: it was the only legal one
    int firstAttackerMove;
    bool finished = false;
};

// How much material the attacker wins in `line`, in centipawns (pawn 100,
// knight and bishop 300, rook 500, queen 900): from before the line to its
// end. Can be negative.
int material_won(const Board& start, const std::vector<Move>& line, int firstAttackerMove = 1);

extern int explain_variant;
extern double explain_margin;  // for experiments while tuning (tools/explain_check --variant)
