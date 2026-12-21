#pragma once

#include <optional>
#include <string>
#include <vector>

#include "board.h"
#include "move.h"
#include "tactics.h"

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

// What a winning line does, in words for a player.
struct LineStory {
    // The line ends in mate, after this many of the attacker's moves (0: no mate).
    int mateIn = 0;
    std::string mateName;   // the mating pattern, "a back-rank mate", if it has a name we trust
    Motif mateMotif = Motif::MATE;  // ... and which one it is (MATE: none)
    // What the attacker comes out with, against what it gives: "wins the
    // queen for a knight", "gets a new queen". Empty for a mate.
    std::string won;
    // How: a few sentences, in the order they happen in the line, each about
    // one move: "13. Nd5 forks the queen and the rook".
    std::vector<std::string> how;
    std::vector<Tactic> named;  // the tactics behind `how`
    std::string firstMove;      // the attacker's first move: "13. Nd5" (also when empty())
    // Nothing to tell: the line neither mates nor wins at least a pawn. Then
    // the detector isn't asked, as its names were only measured on lines
    // that win something.
    bool empty() const { return mateIn == 0 && won.empty(); }
    // "wins the queen for a knight" / "mates in 3" / "mates": for "White ..."
    // or "..., which ...".
    std::string what() const;
    // All of it, for `who` ("White"): "White wins the queen: 13. Nd5 forks the
    // king and the queen." / "Black mates with 15... Qg2#." Empty if empty().
    std::string sentence(const std::string& who) const;
};

// Tells the story of `line` from `start` (as find_tactics: the attacker's
// first move is line[firstAttackerMove]).
LineStory tell(const Board& start, const std::vector<Move>& line, int firstAttackerMove = 1);

// How much material the attacker wins in `line`, in centipawns (pawn 100,
// knight and bishop 300, rook 500, queen 900): from before the line to its
// end. Can be negative.
int material_won(const Board& start, const std::vector<Move>& line, int firstAttackerMove = 1);
