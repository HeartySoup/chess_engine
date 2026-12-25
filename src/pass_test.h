#pragma once

#include <optional>
#include <string>
#include <vector>

#include "board.h"
#include "move.h"
#include "plan.h"

// ---------------------------------------------------------------------------
// What if the player had done nothing? For mistakes that lose nothing one can
// point at, that question still tells what kind of mistake it was:
//
//   THREAT   one answer hurts just as much after a pass: it was a threat
//            already, and the move does nothing about it
//   ALLOWED  one answer hurts after the move but not after a pass: it's the
//            move that makes it strong, and the board shows why
//   URGENT   passing would have been no worse than the move: something had to
//            be done at once, though there's no single threat to name
//
// The same answer is tried in both positions, and compared with the best one
// after it. All of it is measured, nothing is a rule of thumb.
//
// How often does Stockfish agree? Measured by tools/mistake_check on 779
// mistakes from 800 games that nothing here was chosen on: THREAT 18 of 23,
// URGENT 138 of 161 (86%). ALLOWED was only right 34 of 51 times on those and
// 800 others, so now it's told only with a reason on the board, "The knight on
// f3 was keeping the pawn out of g5". Those are rare: 4 of 6 were right, too
// few to know how sure they are.
//
// Used like PlanBuilder: search position() with line_count() lines and
// nodes() nodes, and give the lines to answer(), until done().
// ---------------------------------------------------------------------------
class PassTest {
public:
    PassTest(const Board& before, Move played);

    bool done() const { return stage == DONE; }
    const Board& position() const { return now; }
    int line_count() const { return stage == AFTER || stage == PASSED ? 2 : 1; }
    int nodes() const;
    void answer(const std::vector<PlanLine>& lines);

    enum Kind { NOTHING, THREAT, ALLOWED, URGENT };
    struct Result {
        Kind kind = NOTHING;
        Move answer;             // the threat, or what is allowed
        std::vector<Move> line;  // how it goes on after the mistake
        std::string text;        // "Black was already threatening 16... Qc5+, and this doesn't stop it."
    };
    const Result& result() const { return found; }

    static constexpr int NODES = 1000000;
    // In points (0 to 1), as everywhere. A smaller mistake isn't looked at.
    static constexpr double LEAST_LOST = 0.07;
    // A single threat has to be this much better than any other answer.
    static constexpr double THREAT_ALONE = 0.06, ALLOWED_ALONE = 0.03;
    static constexpr double PART = 0.5;       // of what the mistake cost
    static constexpr double AS_BAD = 0.1;     // passing is no worse, up to this part of it

private:
    enum Stage { BEFORE, AFTER, PASSED, ANSWER_PASSED, THREAT_AFTER, DONE };
    // What an answer leaves the player.
    struct Try { Move move; double points = 1; std::vector<Move> line; };
    void go(Stage next);
    void judge();
    static const Try* find(const std::vector<Try>& tries, Move m);
    static double others(const std::vector<Try>& tries, Move m);  // the best of them

    Board before, after, passed, now;
    Move played;
    Stage stage = BEFORE;
    double best = 0;
    std::vector<Try> afterMove, afterPass;
    Result found;
};
