#pragma once

#include <algorithm>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "board.h"
#include "line_words.h"
#include "move.h"
#include "plan.h"

// ---------------------------------------------------------------------------
// The pawn that breaks the position: is this weak pawn the REASON why somebody is
// better? The board is asked: a pawn is added that guards it, and the engine says how
// much of the lead is gone. An extra pawn always costs something, so the same pawn is
// also added in other places, and only what is special about guarding this one counts.
//
//   1rb2rk1/p1qnp1b1/1p3npp/2p1p3/2P5/2N1BNPP/PP3PB1/R2QR1K1 w: guard g6, and nearly
//   all of White's lead is gone. Guard e5, and it's half of that. So it's g6.
//
// Tried before, and not enough:
//   - what is weak at first sight: a pawn that only the king protects is taken in 5% of
//     Stockfish's best lines, no more than others (797 positions)
//   - what our best line goes for: Stockfish's goes for the same one in 64%
//   - moving one of their pawns there, not adding it: right, but it takes a pawn away
//     somewhere else, and that hides nearly everything
// What does say something at first sight is who can JOIN IN: if more pieces can come to
// attack it than can come to protect it, it's taken in 40-58%. That is told with it.
//
// Used like PlanBuilder: search position() with one line and nodes() nodes, and give the
// lines to answer(), until done(). Measured with tools/target_check.
// ---------------------------------------------------------------------------
struct KeyTarget {
    struct Way { Square from; Move move; };  // a piece, and how it gets there
    Color side = WHITE;                      // who goes for it
    Square square = NO_SQUARE;
    Bitboard attackers = 0, guards = 0;      // already there
    std::vector<Way> join, help;             // who can join in after one safe quiet move, and who can still protect it
    bool never = false;                      // no pawn can ever protect it
    bool cover = false;                      // it stands right in front of its king
    bool king = false;                       // the king can still come to protect it
    // How much of the lead a pawn on `guard` would take away, more than elsewhere
    // (centipawns), and how big the lead is.
    int gain = 0, lead = 0;
    Square guard = NO_SQUARE;
    // More on the way than there are guards?
    int balance() const;
};
// All pawns of the other side that no pawn protects, for the side that goes for them.
std::vector<KeyTarget> targets_of(const Board& start, Color side);

// What the line does with it. Counted in own moves, 1 is the best move; 0: nothing.
struct TargetInLine {
    std::vector<std::pair<int, Move>> hits;  // moves that attack it with one more piece (index in the line)
    int taken = -1;                          // the index of the move that takes it
    bool won = false;                        // ... and that wins material
};
TargetInLine in_line(const Board& start, const KeyTarget& t, const std::vector<Move>& line);

// Is it worth telling? Only if the line does something about it: without that, only 5
// of 9 were right. With it, and somebody better: 60 of 66 on games that nothing was
// tuned on, and 29 of 33 on others later.
bool is_told(const Board& start, const KeyTarget& t, const std::vector<Move>& line);
// Those of them that are told: the one that the line takes first, then the biggest.
std::vector<KeyTarget> told_targets(const Board& start, const std::vector<KeyTarget>& all, const std::vector<Move>& line);

// In words, to "you" (the side to move). `name`: "Key target: the pawn on g6"; `why`:
// what can be seen on the board; `proof`: what the test said; `how`: what the line does
// with it, or empty.
struct TargetWords { std::string name, why, proof, how; Bitboard squares = 0; std::vector<Move> moves; bool first = false; };
TargetWords target_words(const Board& start, const KeyTarget& t, const std::vector<Move>& line);

// The plan that is built around it, for the side that goes for it. `goal`, how it is
// carried out, why there, and what changes when it's gone.
struct TargetPlan { std::string goal, why, gain; std::vector<Move> moves; Bitboard squares = 0; };
std::optional<TargetPlan> target_plan(const Board& start, const KeyTarget& t, const std::vector<Move>& line);

class TargetFinder {
public:
    explicit TargetFinder(const Board& start);
    bool done() const { return finished; }
    const Board& position() const { return wanted; }
    int line_count() const { return 1; }
    int nodes() const { return size; }
    void answer(const std::vector<PlanLine>& lines);
    double progress() const { return finished ? 1 : std::min(0.95, double(answers.size()) / 24); }
    // The two that matter most for each side, if there are any. The biggest first. (Two may
    // be about as good; then the best line decides which one is told: is_told.)
    const std::vector<KeyTarget>& result() const { return found; }

    static constexpr int LOOK = 150000, SURE = 500000;  // nodes
    // Centipawns, in all looks. From 80 on Stockfish agreed with 21 of 21 after two looks,
    // below that only with 19 of 26: so there's a third one. With it 20 of 21 are right
    // on 300 games that none of this was chosen on (and 42 of 44 on those it was).
    static constexpr int GAIN = 40, CLEAR = 80, LONG = 2000000;
    static constexpr int MOST = 2;        // for each side
    static constexpr int BETTER = 40;     // only who is better has a lead that needs a reason
    static constexpr int DECIDED = 450;   // a pawn more or less says nothing any more

private:
    struct Missing {};  // as in Commentator (commentary.h)
    int ask(const Board& at, int nodes);
    void study();
    Board start, wanted;
    int size = 0;
    bool finished = false;
    std::map<std::string, int> answers;
    std::vector<KeyTarget> found;
};
