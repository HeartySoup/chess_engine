#include "quiet.h"

#include <algorithm>
#include <bit>

#include "explain.h"
#include "movegen.h"
#include "notation.h"
#include "why_lost.h"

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

std::optional<PlainLoss> plain_loss(const Board& before, const std::vector<Move>& best, const std::vector<Move>& bad) {
    if (best.empty() || bad.size() < 2 || material_cost(before, best, bad) < 100) return std::nullopt;
    for (const bool missed : {false, true}) {
        const int first = missed ? 0 : 1;
        std::vector<Move> line = to_quiet_end(before, missed ? best : bad);
        const std::string won = tell(before, line, first).won;
        if (won.empty()) continue;
        // Only up to where it's won for good: what comes after changes nothing.
        while (int(line.size()) > first + 1 && tell(before, {line.begin(), line.end() - 1}, first).won == won) line.pop_back();
        PlainLoss loss{missed, won, false, {line.begin() + first, line.end()}, material_won(before, line, first)};
        // Was something just captured? Then see what is won in the whole trade.
        if (missed && before.moves_made() > 0 && before.last_move().is_capture()) {
            Board earlier = before;
            const Move last = earlier.last_move();
            earlier.undo_move();
            line.insert(line.begin(), last);
            loss.back = material_won(earlier, line, 1) < 100;
        }
        return loss;
    }
    return std::nullopt;
}

namespace {
std::vector<Move> with_first(Move first, const std::vector<Move>& rest) {
    std::vector<Move> whole = {first};
    whole.insert(whole.end(), rest.begin(), rest.end());
    return whole;
}
// Whichever way both sides go on: it's never less than a pawn.
bool always_loses(const Board& before, Move played, const std::vector<std::vector<Move>>& bests, const std::vector<std::vector<Move>>& answers) {
    for (const std::vector<Move>& answer : answers)
        for (const std::vector<Move>& good : bests) if (!plain_loss(before, good, with_first(played, answer))) return false;
    return !answers.empty() && !bests.empty();
}
}  // namespace

std::optional<PlainLoss> agreed_loss(const Board& before, Move played, const std::vector<std::vector<Move>>& bests, const std::vector<std::vector<Move>>& answers, const std::vector<Move>& best, const std::vector<Move>& bad) {
    if (!always_loses(before, played, bests, answers)) return std::nullopt;
    std::optional<PlainLoss> loss = plain_loss(before, best, bad);
    if (!loss) return loss;
    const int first = loss->missed ? 0 : 1;
    for (const std::vector<Move>& moves : loss->missed ? bests : answers) {
        const std::vector<Move> line = to_quiet_end(before, loss->missed ? moves : with_first(played, moves));
        loss->exact = loss->exact && tell(before, line, first).won == loss->won;
        loss->amount = std::min(loss->amount, material_won(before, line, first));
    }
    // It isn't lost in all of them, after all (the other kind of loss is).
    if (loss->amount < 100) return std::nullopt;
    return loss;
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
        case PASS_TEST: return passTest->position();
        default: return now;
    }
}
int QuietMistake::line_count() const { return stage == MINE ? mine->line_count() : stage == THEIRS ? theirs->line_count() : stage == WORTH ? without->line_count() : stage == PASS_TEST ? passTest->line_count() : 1; }
int QuietMistake::nodes() const { return stage == MINE ? mine->nodes() : stage == THEIRS ? theirs->nodes() : stage == WORTH ? without->nodes() : stage == PASSED ? PASS[passes.size() - 1] : stage == PASS_TEST ? passTest->nodes() : SECOND_OPINION; }

void QuietMistake::answer(const std::vector<PlanLine>& lines) {
    if (stage == MINE) {
        mine->answer(lines);
        if (!mine->done()) return;
        const GamePlan& plan = mine->plan();
        // The engine would have played it too.
        if (plan.over || plan.line.empty() || plan.line[0] == played) { stage = DONE; return; }
        stage = THEIRS;
        if (theirs->done()) stage = DONE;
    } else if (stage == THEIRS) {
        theirs->answer(lines);
        if (!theirs->done()) return;
        const GamePlan& plan = theirs->plan();
        if (plan.over || plan.line.empty()) { stage = DONE; return; }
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
    } else if (stage == PASSED) {
        std::vector<Move>& line = passes.back();
        const bool stuck = lines.empty() || lines[0].moves.empty();
        if (!stuck) {
            line.push_back(lines[0].moves[0]);
            now.make_move(line.back());
        }
        if (stuck || int(line.size()) >= PlanBuilder::PLIES || over(now)) next_pass();
    } else if (stage == PASS_TEST) {
        passTest->answer(lines);
        if (passTest->done()) stage = DONE;
    }
}

void QuietMistake::next_pass() {
    now = passed_position(before);
    if (passes.size() == std::size(PASS) || over(now)) { stage = DONE; return; }
    stage = PASSED;
    passes.emplace_back();
}

void QuietMistake::try_pass() {
    passTest.emplace(before, played);
    stage = passTest->done() ? DONE : PASS_TEST;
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
    lossFound = agreed_loss(before, played, mine->plan().played, theirs->plan().played, best, bad);
    for (QuietReason& r : found) {
        r.confirmed = r.missed ? shown(before, best, r.idea) && !shown(before, bad, r.idea)
                               : shown(after, answers, r.idea) && !shown(good, restOfBest, r.idea);
        if (r.idea.kind != IdeaKind::WIN_MATERIAL) continue;
        r.material = material_cost(before, best, bad);
        // (Without a loss that all lines agree on, only half of these held.)
        if (r.material < 100 || !lossFound) r.confirmed = false;
    }
    if (!lossFound && !reason()) try_pass();
    else if (lossFound && !lossFound->missed && !before.in_check()) next_pass();
}

bool QuietMistake::loses_in_plans() const { return always_loses(before, played, mine->plan().played, theirs->plan().played); }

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
        without.emplace(found[at].missed ? before : after, found[at].idea, enough());
        if (!without->done()) return;
    }
    std::stable_sort(found.begin(), found.end(), [](const QuietReason& a, const QuietReason& b) { return a.worth > b.worth; });
    // Only worth the time if there is something to confirm.
    if (loses_in_plans() || std::any_of(found.begin(), found.end(), [&](const QuietReason& r) { return r.always || r.worth >= enough(); })) play_again(AGAIN_BEST);
    else try_pass();
}

std::optional<QuietReason> QuietMistake::reason() const {
    if (stage == DONE)
        for (const QuietReason& r : found) if (r.confirmed && (r.always || r.worth >= enough())) return r;
    return std::nullopt;
}

double QuietMistake::enough() const { return std::max(LEAST, PART * lost); }

namespace {
std::string small(std::string s) {
    // (A name at the start keeps its capital.)
    if (!s.empty() && s[0] >= 'A' && s[0] <= 'Z' && s.rfind("White", 0) != 0 && s.rfind("Black", 0) != 0) s[0] = char(s[0] - 'A' + 'a');
    return s;
}
std::string name_of(Color c) { return c == WHITE ? "White" : "Black"; }
}  // namespace

std::string loss_text(const Board& before, Move played, const PlainLoss& l, const std::optional<LossCause>& cause, bool* explained) {
    const Color mover = before.side_to_move();
    const char* least = l.amount >= 900 ? "a queen's worth" : l.amount >= 500 ? "a rook's worth" : l.amount >= 300 ? "a piece's worth" : l.amount >= 200 ? "two pawns' worth" : "a pawn";
    const std::string won = l.exact ? l.won : std::string("wins at least ") + least;
    const bool plain = won.rfind("wins ", 0) == 0 && won.find(" gets ") == std::string::npos;
    std::string text;
    if (!l.missed) text = plain ? "This loses " + won.substr(5) : "After this, " + name_of(opposite(mover)) + " " + won;
    else if (l.back) text = "Better was to take back" + (plain && won.find(" for ") == std::string::npos ? " " + won.substr(5) : "");
    else text = "Instead, " + name_of(mover) + " " + won;
    text += ".";
    // Why? Best is what the move had to do with it.
    const std::string why = cause ? cause->text : l.missed ? why_free(before, l.line) : how_won(before, played, l.line);
    if (!why.empty()) text += " " + why;
    if (explained) *explained = !why.empty();
    return text;
}

QuietMistake::Told QuietMistake::told() const {
    if (stage != DONE) return {};
    const Color mover = before.side_to_move();
    const GamePlan &my = mine->plan(), &their = theirs->plan();
    // A tactic, if the second opinion loses something by it too.
    if (lossFound && !lossFound->missed && !their.tactic.empty()) return {Told::TACTIC, false, their.tactic.sentence(name_of(opposite(mover))), their.tacticLine};
    if (lossFound && lossFound->missed && !my.tactic.empty() && !my.tacticLine.empty() && my.tacticLine[0] != played) return {Told::TACTIC, true, "Instead, " + my.tactic.sentence(name_of(mover)), my.tacticLine};
    const std::optional<QuietReason> r = reason();
    if (lossFound) {
        const PlainLoss& l = *lossFound;
        const std::optional<LossCause> cause = l.missed ? std::nullopt : why_lost(before, played, l.line, passes);
        bool explained = false;
        std::string text = loss_text(before, played, l, cause, &explained);
        if (!explained && r && r->idea.kind == IdeaKind::WIN_MATERIAL && r->missed == l.missed && !r->idea.because.empty())
            text += " Why: " + small(in_names(r->idea.because[0].text, l.missed ? mover : opposite(mover))) + ".";
        return {Told::LOSS, l.missed, text, l.line, cause};
    }
    if (r) return {Told::REASON, r->missed, reason_text(*r), r->missed ? best_line() : answer_line()};
    if (passing().kind != PassTest::NOTHING) return {Told::PASSING, false, passing().text, passing().line};
    return {};
}

std::string QuietMistake::reason_text(const QuietReason& r) const {
    const Color mover = before.side_to_move(), side = r.missed ? mover : opposite(mover);
    const std::string name = name_of(side);
    std::string out = r.missed ? "The better plan for " + name + " was to " : "Now " + name + " can ";
    out += small(in_names(r.idea.goal, side));
    if (r.material >= 100) out += " worth about " + (r.material < 150 ? std::string("a pawn") : std::to_string((r.material + 50) / 100) + " pawns");
    if (!r.idea.how.empty()) out += " (" + r.idea.how + ")";
    out += ".";
    if (!r.idea.because.empty()) out += " Why it works: " + small(in_names(r.idea.because[0].text, side)) + ".";
    if (r.always) return out + (r.missed ? " Every good move did that." : " Every good answer does that.");
    const int points = 5 * std::max(1, int(r.worth * 20 + 0.5));
    return out + " That idea is worth about " + std::to_string(points) + "% of a win.";
}
