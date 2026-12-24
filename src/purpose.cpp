#include "purpose.h"

#include <algorithm>
#include <cmath>

#include "movegen.h"

namespace {
constexpr int FEW = 4, MANY = 10;  // lines to choose from: first a few, and more if all of them have the idea

double points(LineScore s) { return (win_chances(s) + 1) / 2; }

bool over(const Board& b) {
    MoveList moves;
    generate_legal_moves(b, moves);
    return moves.size() == 0 || b.halfmove_clock() >= 100 || b.repetitions() >= 1 || b.is_insufficient_material();
}
}  // namespace

WithoutIdea::WithoutIdea(const Board& from, const Idea& what) : start(from), now(from), idea(what), lineCount(FEW) { finished = over(now); }

bool WithoutIdea::carried_out_by(const std::vector<Move>& next) const {
    std::vector<Move> all = moves;
    for (Move m : next) if (int(all.size()) < PlanBuilder::PLIES) all.push_back(m);
    const std::vector<Idea> found = find_ideas(start, to_quiet_end(start, all));
    return std::any_of(found.begin(), found.end(), [&](const Idea& i) { return same_idea(i, idea); });
}

void WithoutIdea::answer(const std::vector<PlanLine>& lines) {
    if (finished) return;
    if (lines.empty() || lines[0].moves.empty()) { finished = true; return; }
    const PlanLine* chosen = &lines[0];
    if (now.side_to_move() == start.side_to_move()) {
        const auto clear = std::find_if(lines.begin(), lines.end(), [&](const PlanLine& l) { return !l.moves.empty() && !carried_out_by(l.moves); });
        if (clear == lines.end()) {
            // Fewer lines than asked for: there are no other moves.
            if (lineCount == FEW && int(lines.size()) == FEW) { lineCount = MANY; return; }
            forced = finished = true;
            return;
        }
        chosen = &*clear;
        const double loss = std::max(0.0, points(lines[0].score) - points(chosen->score));
        if (moves.empty()) { firstPoints = points(lines[0].score); firstLoss = loss; }
        lastPoints = points(chosen->score);
        lost += loss;
        lineCount = FEW;
    }
    moves.push_back(chosen->moves[0]);
    now.make_move(chosen->moves[0]);
    finished = int(moves.size()) >= PlanBuilder::PLIES || over(now);
}

IdeaWorth::IdeaWorth(const Board& from, const Idea& what, double least) : start(from), idea(what), enough(least), without(from, what) { next(); }

void IdeaWorth::answer(const std::vector<PlanLine>& lines) {
    if (finished) return;
    without.answer(lines);
    next();
}

void IdeaWorth::next() {
    while (!finished && without.done()) {
        if (without.unavoidable()) { result.reset(); finished = true; return; }
        result = second ? std::min(*result, without.worth()) : without.worth();
        if (second || *result < enough) { finished = true; return; }
        second = true;
        without = WithoutIdea(start, idea);
    }
}

int next_to_value(const GamePlan& plan) {
    if (plan.purpose >= 0 && !plan.ideas[plan.purpose].valued) return plan.purpose;
    for (std::size_t i = 0; i < plan.ideas.size(); ++i)
        if (plan.ideas[i].weight >= IDEA_LIKELY && !plan.ideas[i].valued) return int(i);
    return -1;
}

std::string worth_text(const GamePlan& plan, const Idea& idea) {
    if (!idea.valued) return "";
    if (!idea.worth) return "It comes by itself: every good move leads to it.";
    if (*idea.worth < 0.03) return "Not much by itself: there's a way without it that is about as good.";
    const double now = points(plan.score);
    const int from = 5 * int(std::lround(20 * now)), to = std::min(from - 5, 5 * int(std::lround(20 * (now - *idea.worth))));
    // Someone who stands badly has little left to lose.
    if (from < 10) return "Without it, your chances get even worse.";
    return "Without it, your chances drop from about " + std::to_string(from) + "% to " + (to < 5 ? "almost none." : std::to_string(to) + "%.");
}
