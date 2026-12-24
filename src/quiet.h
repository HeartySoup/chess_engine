#pragma once

#include <optional>
#include <string>
#include <vector>

#include "board.h"
#include "plan.h"
#include "purpose.h"

// ---------------------------------------------------------------------------
// Why was a quiet move a mistake? If nothing can be won by it, there is no
// tactic to tell (explain.h). Then the reason is in the plans:
//
//   MISSED   an idea of the player's best plan that is gone after the move
//   ALLOWED  an idea that the opponent has after the move, and wouldn't have
//            had after the best one
//
// There are always such differences, and most have nothing to do with it. So
// only an idea that starts with the very next move counts, and each is taken
// away (purpose.h): it's told as the reason only if its side does worse
// without it, by at least half of what the mistake cost.
//
// And then there is a second opinion: both moves are played out once more,
// with more thinking, and the idea must again be there after the one and not
// after the other.
//
// Measured by tools/quiet_check --human on 912 mistakes (0.1 points or more)
// from 1,507 games between people. A tactic explains 19% of them. Of the
// others 30% get a reason. Checked by an engine that thinks five times as
// long, 88% of these held in every way: the idea is there after the one move,
// not after the other, and costs as much to do without. (85% on the half of
// the games that was kept for the end.) For the rest it's better to say
// nothing.
//
// Used like PlanBuilder: search position() with line_count() lines and
// nodes() nodes, and give the lines to answer(), until done().
// ---------------------------------------------------------------------------
struct QuietReason {
    bool missed = true;  // or else allowed
    Idea idea;
    double worth = 0;    // in points, see IdeaWorth
    // Every good move does it: a rook that two pawns can take. There's no
    // telling what it would be like without, so all that was lost counts.
    bool always = false;
    int material = 0;    // for WIN_MATERIAL: how much, see material_cost
    bool confirmed = false;  // by the second opinion
};

// How much worse off in pieces (in centipawns) the side to move at `before`
// comes out of the line `bad` than out of `best`. Both are counted from
// `before`, up to where the trades are over: so taking back what was just
// captured isn't winning anything.
int material_cost(const Board& before, const std::vector<Move>& best, const std::vector<Move>& bad);

class QuietMistake {
public:
    // `played` is the mistake, and `lost` the points it cost.
    QuietMistake(const Board& before, Move played, double lost);

    bool done() const { return stage == DONE; }
    const Board& position() const;
    int line_count() const;
    int nodes() const;
    void answer(const std::vector<PlanLine>& lines);

    // All differences that were looked at, those worth most first.
    const std::vector<QuietReason>& differences() const { return found; }
    // The one that explains the mistake, if there is one.
    std::optional<QuietReason> reason() const;
    // There is a tactic in one of the plans, so it isn't a quiet mistake.
    bool tactical() const { return !mine->plan().tactic.empty() || !theirs->plan().tactic.empty(); }
    // The best move and how it goes on; and the same after the mistake.
    const std::vector<Move>& best_line() const { return mine->plan().line; }
    const std::vector<Move>& answer_line() const { return theirs->plan().line; }

    // It in words, by the names of the sides: "Now Black can put a rook on the
    // open d-file: 15... Rd8. That works because ..." Empty without a reason.
    std::string text() const;

    // What the idea has to be worth: this part of what was lost, and at least
    // this much. What the opponent gets must be worth more to be believed.
    static constexpr double PART = 0.5, LEAST_MISSED = 0.03, LEAST_ALLOWED = 0.1;
    // Smaller mistakes aren't explained: only 68% of their reasons held.
    static constexpr double LEAST_LOST = 0.1;
    static constexpr int MOST = 3;  // differences of each kind that are looked at
    static constexpr int SECOND_OPINION = 300000;  // nodes per move

private:
    enum Stage { MINE, THEIRS, WORTH, AGAIN_BEST, AGAIN_PLAYED, DONE };
    void compare();     // both plans are there
    void next_worth();
    double enough(const QuietReason& r) const;  // to explain the mistake
    void play_again(Stage which);
    void confirm();     // both are played out again

    Board before, after;
    Move played;
    double lost;
    Stage stage = MINE;
    std::optional<PlanBuilder> mine, theirs;
    std::vector<QuietReason> found;
    std::size_t at = 0;                 // in `found`
    std::optional<IdeaWorth> without;
    Board now;                          // the second opinion: where it is,
    std::vector<Move> best, bad;        // and the lines so far, both from `before`
};
