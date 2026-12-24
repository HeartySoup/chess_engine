#pragma once

#include <optional>
#include <vector>

#include "board.h"
#include "plan.h"

// ---------------------------------------------------------------------------
// What is an idea worth? A line of the engine carries out several ideas at
// once: it puts a rook on the open file, trades a knight and takes space. Which
// of them is what the line is for?
//
// The same way as with the causes (cause_test.cpp), it's found out by taking
// it away: the side plays the best it can from the same position, but isn't
// allowed to carry out this one idea. What it can expect less at the end is
// what the idea is worth. If other moves do just as well, the idea is nice to
// have, but not the point.
//
// Used like PlanBuilder, one look of the engine at a time:
//
//   WithoutIdea w(start, idea);
//   while (!w.done()) {
//       ...search w.position() with w.line_count() lines and NODES nodes...
//       w.answer(lines);
//   }
//   w.worth()
// ---------------------------------------------------------------------------
class WithoutIdea {
public:
    // The side to move at `start` is the one whose idea it is.
    WithoutIdea(const Board& start, const Idea& idea);

    bool done() const { return finished; }
    const Board& position() const { return now; }
    int line_count() const { return now.side_to_move() == start.side_to_move() ? lineCount : 1; }
    void answer(const std::vector<PlanLine>& lines);  // best first

    // The points (0 to 1, see review.h) that the side gives up to stay clear
    // of the idea: at each of its moves, the best one against the best one
    // without the idea, in the same look of the engine.
    double worth() const { return lost; }
    // The same, but only from the first look to the last: what it expected
    // at the start, against what it can expect in the end.
    double drop() const { return firstPoints - lastPoints; }
    // What it gave up at its very first move.
    double at_once() const { return firstLoss; }
    // It couldn't stay clear of it: every good move led there. Then worth()
    // is only what it lost until then, and the idea comes by itself.
    bool unavoidable() const { return forced; }
    // What it played instead.
    const std::vector<Move>& line() const { return moves; }

    static constexpr int NODES = 100000;  // per look

private:
    bool carried_out_by(const std::vector<Move>& next) const;  // after the moves so far

    Board start, now;
    Idea idea;
    std::vector<Move> moves;
    int lineCount;
    double lost = 0, firstPoints = 0, lastPoints = 0, firstLoss = 0;
    bool forced = false, finished = false;
};

// The worth of an idea as the app tells it. One try can be far off, as every
// move of it hangs on a short look. So it's tried twice, the second time with
// twice the thinking, and the lower number counts. On 238 ideas from games,
// checked by an engine that thought ten times as long: of those worth 0.05 or
// more here, 94% did cost something there (0.03 or more), and of those worth
// 0.2 or more, all of them.
class IdeaWorth {
public:
    // If the first try comes out below `enough`, there is no second one.
    IdeaWorth(const Board& start, const Idea& idea, double enough = 0);

    bool done() const { return finished; }
    const Board& position() const { return without.position(); }
    int line_count() const { return without.line_count(); }
    int nodes() const { return second ? 2 * WithoutIdea::NODES : WithoutIdea::NODES; }
    void answer(const std::vector<PlanLine>& lines);

    // Nothing if the side can't stay clear of the idea: it comes by itself.
    std::optional<double> worth() const { return result; }

private:
    void next();  // the first try is over: on to the second, or done

    Board start;
    Idea idea;
    double enough;
    WithoutIdea without;
    bool second = false, finished = false;
    std::optional<double> result;
};

// The ideas of a finished plan that are given a worth: the likely ones, the
// main purpose first. The next one that has none yet, or -1.
int next_to_value(const GamePlan& plan);

// For the card: "Without it, your chances drop from about 60% to 45%." The
// chances are the points a side can expect, so a sure draw is 50%. In steps of
// five, as they aren't more exact than that. Empty if it isn't valued yet.
std::string worth_text(const GamePlan& plan, const Idea& idea);
