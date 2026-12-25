#include "pass_test.h"

#include <algorithm>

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
double points(const LineScore& s) { return (win_chances(s) + 1) / 2; }
std::string name_of(Color c) { return c == WHITE ? "White" : "Black"; }
}  // namespace

PassTest::PassTest(const Board& from, Move move) : before(from), after(from), now(from), played(move) {
    after.make_move(move);
    // In check there is no passing.
    if (before.in_check() || over(before) || over(after)) { stage = DONE; return; }
    passed = passed_position(before);
    if (over(passed)) stage = DONE;
}

int PassTest::nodes() const {
    return stage == BEFORE ? NODES : stage == AFTER || stage == PASSED ? NODES * 3 / 2 : NODES * 7 / 10;
}

const PassTest::Try* PassTest::find(const std::vector<Try>& tries, Move m) {
    const auto it = std::find_if(tries.begin(), tries.end(), [&](const Try& t) { return t.move == m; });
    return it == tries.end() ? nullptr : &*it;
}
double PassTest::others(const std::vector<Try>& tries, Move m) {
    double least = 1;
    for (const Try& t : tries) if (t.move != m) least = std::min(least, t.points);
    return least;
}

void PassTest::go(Stage next) {
    stage = next;
    if (stage == AFTER) now = after;
    else if (stage == PASSED) now = passed;
    // What the best answer to the one does in the other. (Not if it was among
    // the best there anyway, or can't be played.)
    while (stage == ANSWER_PASSED || stage == THREAT_AFTER) {
        const bool pass = stage == ANSWER_PASSED;
        const Move m = (pass ? afterMove : afterPass)[0].move;
        now = pass ? passed : after;
        const Move same = find(pass ? afterPass : afterMove, m) ? Move() : parse_uci(now, m.to_uci());
        if (!same.is_null()) {
            now.make_move(same);
            if (!over(now)) return;
            (pass ? afterPass : afterMove).push_back({m, now.in_check() ? 0 : 0.5, {m}});
        }
        stage = pass ? THREAT_AFTER : DONE;
    }
    if (stage == DONE) judge();
}

void PassTest::answer(const std::vector<PlanLine>& lines) {
    if (done()) return;
    if (lines.empty() || lines[0].moves.empty()) { stage = DONE; return; }
    if (stage == BEFORE) {
        best = points(lines[0].score);
        go(AFTER);
    } else if (stage == AFTER || stage == PASSED) {
        for (const PlanLine& l : lines) if (!l.moves.empty()) (stage == AFTER ? afterMove : afterPass).push_back({l.moves[0], 1 - points(l.score), l.moves});
        go(stage == AFTER ? PASSED : ANSWER_PASSED);
    } else {
        const bool pass = stage == ANSWER_PASSED;
        const Move m = (pass ? afterMove : afterPass)[0].move;
        std::vector<Move> line = {m};
        line.insert(line.end(), lines[0].moves.begin(), lines[0].moves.end());
        (pass ? afterPass : afterMove).push_back({m, points(lines[0].score), line});
        go(pass ? THREAT_AFTER : DONE);
    }
}

void PassTest::judge() {
    const double lost = best - afterMove[0].points;
    if (lost < LEAST_LOST) return;
    const std::string us = name_of(before.side_to_move()), them = name_of(opposite(before.side_to_move()));
    const double enough = std::max(LEAST_LOST, PART * lost);
    for (const Move m : {afterMove[0].move, afterPass[0].move}) {
        const Try *now_ = find(afterMove, m), *then = find(afterPass, m);
        if (!now_ || !then || best - now_->points < enough || best - then->points < enough) continue;
        if (others(afterPass, m) - then->points < THREAT_ALONE || others(afterMove, m) - now_->points < THREAT_ALONE) continue;
        found = {THREAT, m, now_->line, them + " was already threatening " + line_to_san(after, {m}) + ", and this doesn't stop it."};
        return;
    }
    const Try& first = afterMove[0];
    const Try* then = find(afterPass, first.move);
    if (others(afterMove, first.move) - first.points >= ALLOWED_ALONE && (then ? then->points : 1) - first.points >= PART * lost && afterPass[0].points - first.points >= PART * lost) {
        // Only told if the board shows why (see pass_test.h).
        if (const auto why = why_possible(before, played, first.move))
            found = {ALLOWED, first.move, first.line, "This is what makes " + line_to_san(after, {first.move}) + " strong. " + why->text};
        return;
    }
    if (afterPass[0].points - first.points <= AS_BAD * lost)
        found = {URGENT, first.move, first.line, us + " had to do something at once: this move is no better than doing nothing."};
}
