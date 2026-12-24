#include "quiet.h"

#include <algorithm>
#include <bit>

#include "movegen.h"

namespace {
bool over(const Board& b) {
    MoveList moves;
    generate_legal_moves(b, moves);
    return moves.size() == 0 || b.halfmove_clock() >= 100 || b.repetitions() >= 1 || b.is_insufficient_material();
}
Board after_move(Board b, Move m) {
    b.make_move(m);
    return b;
}
bool among(const std::vector<Idea>& ideas, const Idea& idea) {
    return std::any_of(ideas.begin(), ideas.end(), [&](const Idea& i) { return same_idea(i, idea); });
}
// What `side` has, less what the other one has.
int balance(const Board& b, Color side) {
    constexpr int VALUE[] = {100, 300, 300, 500, 900};
    int sum = 0;
    for (int t = PAWN; t <= QUEEN; ++t) sum += VALUE[t] * (std::popcount(b.pieces(side, PieceType(t))) - std::popcount(b.pieces(opposite(side), PieceType(t))));
    return sum;
}
}  // namespace

int material_cost(const Board& before, const std::vector<Move>& best, const std::vector<Move>& bad) {
    const Color side = before.side_to_move();
    const auto after = [&](const std::vector<Move>& line) {
        Board b = before;
        for (Move m : to_quiet_end(before, line)) b.make_move(m);
        return balance(b, side);
    };
    return after(best) - after(bad);
}

QuietMistake::QuietMistake(const Board& from, Move move, double points)
    : before(from), after(after_move(from, move)), played(move), lost(points) {
    mine.emplace(before, before.side_to_move());
    theirs.emplace(after, after.side_to_move());
    if (mine->done() || lost < LEAST_LOST) stage = DONE;
}

const Board& QuietMistake::position() const {
    switch (stage) {
        case MINE: return mine->position();
        case THEIRS: return theirs->position();
        case WORTH: return without->position();
        default: return now;
    }
}
int QuietMistake::line_count() const { return stage == MINE ? mine->line_count() : stage == THEIRS ? theirs->line_count() : stage == WORTH ? without->line_count() : 1; }
int QuietMistake::nodes() const { return stage == MINE ? mine->nodes() : stage == THEIRS ? theirs->nodes() : stage == WORTH ? without->nodes() : SECOND_OPINION; }

void QuietMistake::answer(const std::vector<PlanLine>& lines) {
    if (stage == MINE) {
        mine->answer(lines);
        if (!mine->done()) return;
        const GamePlan& plan = mine->plan();
        // The engine would have played it too, or there is a tactic: that's
        // for explain.h.
        if (plan.over || plan.line.empty() || plan.line[0] == played || !plan.tactic.empty()) { stage = DONE; return; }
        stage = THEIRS;
        if (theirs->done()) stage = DONE;
    } else if (stage == THEIRS) {
        theirs->answer(lines);
        if (!theirs->done()) return;
        const GamePlan& plan = theirs->plan();
        if (plan.over || plan.line.empty() || !plan.tactic.empty()) { stage = DONE; return; }
        compare();
    } else if (stage == WORTH) {
        without->answer(lines);
        if (!without->done()) return;
        found[at].always = !without->worth();
        found[at].worth = without->worth().value_or(lost);
        ++at;
        next_worth();
    } else if (stage == AGAIN_BEST || stage == AGAIN_PLAYED) {
        std::vector<Move>& line = stage == AGAIN_BEST ? best : bad;
        const bool stuck = lines.empty() || lines[0].moves.empty();
        if (!stuck) {
            line.push_back(lines[0].moves[0]);
            now.make_move(line.back());
        }
        if (!stuck && int(line.size()) < PlanBuilder::PLIES && !over(now)) return;
        if (stage == AGAIN_BEST) play_again(AGAIN_PLAYED);
        else confirm();
    }
}

void QuietMistake::play_again(Stage which) {
    stage = which;
    now = which == AGAIN_BEST ? before : after;
    if (which == AGAIN_PLAYED) {
        bad = {played};
        if (over(now)) confirm();
    }
}

void QuietMistake::confirm() {
    stage = DONE;
    // It would have played the "mistake" itself: then nothing is sure here.
    if (best.empty() || best[0] == played) return;
    const auto shown = [](const Board& from, const std::vector<Move>& line, const Idea& idea) { return among(find_ideas(from, to_quiet_end(from, line)), idea); };
    const Board good = after_move(before, best[0]);
    const std::vector<Move> restOfBest(best.begin() + 1, best.end()), answers(bad.begin() + 1, bad.end());
    for (QuietReason& r : found) {
        r.confirmed = r.missed ? shown(before, best, r.idea) && !shown(before, bad, r.idea)
                               : shown(after, answers, r.idea) && !shown(good, restOfBest, r.idea);
        if (r.idea.kind != IdeaKind::WIN_MATERIAL) continue;
        r.material = material_cost(before, best, bad);
        if (r.material < 100) r.confirmed = false;
    }
}

void QuietMistake::compare() {
    const GamePlan &my = mine->plan(), &their = theirs->plan();
    // What the player still does after the mistake, and what the opponent does
    // even after the best move, in any of the play-outs.
    std::vector<Idea> still, anyway;
    auto add = [](std::vector<Idea>& to, const Board& from, const std::vector<Move>& line) {
        for (Idea& idea : find_ideas(from, to_quiet_end(from, line))) to.push_back(std::move(idea));
    };
    for (const std::vector<Move>& line : their.played) {
        std::vector<Move> whole = {played};
        whole.insert(whole.end(), line.begin(), line.end());
        add(still, before, whole);
    }
    const Board afterBest = after_move(before, my.line[0]);
    for (const std::vector<Move>& line : my.played) add(anyway, afterBest, {line.begin() + 1, line.end()});
    for (const bool missed : {true, false}) {
        int count = 0;
        const Move first = (missed ? my : their).line[0];
        for (const Idea& idea : missed ? my.ideas : their.ideas)
            if (idea.weight >= IDEA_LIKELY && std::find(idea.moves.begin(), idea.moves.end(), first) != idea.moves.end() && !among(missed ? still : anyway, idea) && count++ < MOST) found.push_back({missed, idea});
    }
    stage = WORTH;
    next_worth();
}

void QuietMistake::next_worth() {
    for (; at < found.size(); ++at) {
        without.emplace(found[at].missed ? before : after, found[at].idea, enough(found[at]));
        if (!without->done()) return;
    }
    std::stable_sort(found.begin(), found.end(), [](const QuietReason& a, const QuietReason& b) { return a.worth > b.worth; });
    // Only worth the time if there is something to confirm.
    if (std::any_of(found.begin(), found.end(), [&](const QuietReason& r) { return r.always || r.worth >= enough(r); })) play_again(AGAIN_BEST);
    else stage = DONE;
}

std::optional<QuietReason> QuietMistake::reason() const {
    if (stage == DONE)
        for (const QuietReason& r : found) if (r.confirmed && (r.always || r.worth >= enough(r))) return r;
    return std::nullopt;
}

double QuietMistake::enough(const QuietReason& r) const { return std::max(r.missed ? LEAST_MISSED : LEAST_ALLOWED, PART * lost); }

std::string QuietMistake::text() const {
    const std::optional<QuietReason> r = reason();
    if (!r) return "";
    const Color mover = before.side_to_move(), side = r->missed ? mover : opposite(mover);
    const auto small = [](std::string s) {
        // (A name at the start keeps its capital.)
        if (!s.empty() && s[0] >= 'A' && s[0] <= 'Z' && s.rfind("White", 0) != 0 && s.rfind("Black", 0) != 0) s[0] = char(s[0] - 'A' + 'a');
        return s;
    };
    const std::string name = side == WHITE ? "White" : "Black";
    std::string out = r->missed ? "The better plan for " + name + " was to " : "Now " + name + " can ";
    out += small(in_names(r->idea.goal, side));
    if (r->material >= 100) out += " worth about " + (r->material < 150 ? std::string("a pawn") : std::to_string((r->material + 50) / 100) + " pawns");
    if (!r->idea.how.empty()) out += " (" + r->idea.how + ")";
    out += ".";
    if (!r->idea.because.empty()) out += " Why it works: " + small(in_names(r->idea.because[0].text, side)) + ".";
    if (r->always) return out + (r->missed ? " Every good move did that." : " Every good answer does that.");
    const int points = 5 * std::max(1, int(r->worth * 20 + 0.5));
    out += " That idea is worth about " + std::to_string(points) + "% of a win.";
    return out;
}
