#pragma once

#include <optional>
#include <string>
#include <vector>

#include "board.h"
#include "pass_test.h"
#include "plan.h"
#include "purpose.h"
#include "why_lost.h"

// ---------------------------------------------------------------------------
// Why was a move a mistake, if there is no tactic to tell (explain.h)? Often
// it simply loses something, though not at one blow: see PlainLoss. That is
// told if every line of play agrees on it: the three of each plan, and a
// second opinion. If they don't agree on how much, only the least is claimed:
// "at least a pawn".
//
// Otherwise the reason is in the plans:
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
// If there's no such idea either, there is still the question what would have
// happened if the player had passed: pass_test.h.
//
// (Careful with "0.1 points" below: mistake_check uses win_chances of explain.h,
// where that is about 0.6 pawns in an even game. The app uses points_for_score of
// review.h, where it's about 0.9. So the app's mistakes are a bit bigger ones.)
//
// Measured by tools/mistake_check on 779 mistakes (0.1 points or more) from 800
// games between people that nothing here was chosen on. 14% have a tactic, 42%
// lose something, 3% get an idea as the reason, 24% something from the pass
// test. For the other 17% it's better to say nothing. Another engine,
// Stockfish, was asked about all of it, and it calls 87% of them mistakes, too:
//   losses   it loses a pawn or more in 86%, and in 93% in one of its two
//            play-outs. (Its second play-out confirms the first in 94%.)
//   causes   why_lost.h: 97 of 108 right. If it loses something at all, 97 of 101
//   ideas    19 of 24 cost Stockfish about as much to do without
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

// What a mistake loses, without one clear blow behind it (that would be a
// tactic): a pawn that two pieces can take, or a trade that comes out badly.
struct PlainLoss {
    bool missed = false;     // the best move would have won it, or else it's lost
    std::string won;         // as in LineStory: "wins a rook for a knight"
    bool back = false;       // ... which only takes back what was just captured
    std::vector<Move> line;  // until it's won: from after the mistake, or from before it if missed
    int amount = 0;          // in centipawns
    // Every line of play came to exactly this. If not, `amount` is the least
    // of them, and only that much is claimed.
    bool exact = true;
};
// The loss in these lines, if there is one: both from `before`, `bad` with the
// mistake in front.
std::optional<PlainLoss> plain_loss(const Board& before, const std::vector<Move>& best, const std::vector<Move>& bad);
// The same, but only if all lines of play agree on it: the best move and the
// mistake, each played out a few times, and the second opinion.
std::optional<PlainLoss> agreed_loss(const Board& before, Move played, const std::vector<std::vector<Move>>& bests, const std::vector<std::vector<Move>>& answers, const std::vector<Move>& best, const std::vector<Move>& bad);

// "This loses a knight. The pawn on g2 was protecting the knight on f3."
// Without a cause it says how it's won, if that has a name. `explained`: did
// it say more than what is lost?
std::string loss_text(const Board& before, Move played, const PlainLoss& loss, const std::optional<LossCause>& cause, bool* explained = nullptr);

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
    // If it loses nothing and there's no reason: what if the player had passed?
    const PassTest::Result& passing() const { static const PassTest::Result none; return passTest ? passTest->result() : none; }
    // The best move and how it goes on; and the same after the mistake.
    const std::vector<Move>& best_line() const { return mine->plan().line; }
    const std::vector<Move>& answer_line() const { return theirs->plan().line; }
    // All of it, for the tools: the two plans, and the second opinion (from
    // before the mistake, empty if it wasn't needed).
    const GamePlan& best_plan() const { return mine->plan(); }
    const GamePlan& answer_plan() const { return theirs->plan(); }
    const std::vector<Move>& second_best() const { return best; }
    const std::vector<Move>& second_played() const { return bad; }

    // What it loses, if all lines agree on it: those of both plans, and the
    // second opinion.
    const std::optional<PlainLoss>& loss() const { return lossFound; }

    // What to tell about the mistake, by the names of the sides: a tactic that
    // the plans came across, or what it loses, or the reason. "Now Black can
    // put a rook on the open d-file (15... Rd8). Why it works: ..."
    // (The moves that show it aren't in the text: they are in `line`.)
    struct Told {
        enum Kind { NOTHING, TACTIC, LOSS, REASON, PASSING } kind = NOTHING;
        bool missed = false;     // it's about the best move, or else about the answer
        std::string text;
        std::vector<Move> line;  // from before the mistake if missed, or else after it
        std::optional<LossCause> cause = std::nullopt;  // LOSS: what the move had to do with it, if that's known
    };
    Told told() const;

    // What the idea has to be worth: this part of what was lost, and at least
    // this much. What the opponent gets must be worth more to be believed.
    static constexpr double PART = 0.5, LEAST = 0.2;
    // Smaller mistakes aren't explained: only 68% of the ideas held, and 69%
    // of what they were said to lose.
    static constexpr double LEAST_LOST = 0.1;
    static constexpr int MOST = 3;  // differences of each kind that are looked at
    static constexpr int SECOND_OPINION = 300000;  // nodes per move
    static constexpr int PASS[] = {100000, 300000};  // ... each time passing is played out

private:
    enum Stage { MINE, THEIRS, WORTH, AGAIN_BEST, AGAIN_PLAYED, PASSED, PASS_TEST, DONE };
    void compare();     // both plans are there
    void next_worth();
    double enough() const;  // to explain the mistake
    void play_again(Stage which);
    void confirm();     // both are played out again
    void next_pass();   // would it be lost after a pass too?
    void try_pass();    // nothing else to tell: would passing have been as bad?
    bool loses_in_plans() const;
    std::string reason_text(const QuietReason& r) const;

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
    std::optional<PlainLoss> lossFound;
    std::vector<std::vector<Move>> passes;  // from passed_position(before)
    std::optional<PassTest> passTest;
};
