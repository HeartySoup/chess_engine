// Judges what the review says about real mistakes, from the lines that
// mistake_lines saved: does Stockfish agree?
//
//   mistake_check FILE [--part k/n] [--show]
//
//   loss     Stockfish loses material by it too, and the same piece
//   cause    ... and if the player passes, Stockfish wins that piece (when we
//            say that the threat was there before) or doesn't (when we say the
//            move itself did it)
//   tactic   Stockfish wins something or mates, too
//   idea     it's there in Stockfish's line after the one move, not after the
//            other, and costs Stockfish about as much to do without
//   passing  the threat hurts (0.05 points or more) after the move and after a
//            pass; what is allowed hurts that much more after the move than
//            after a pass; and when something was urgent, passing costs that
//            much, and is no better than the move (0.03 at most)
//
// Stockfish doesn't always agree with itself: "either" counts a loss as right
// if one of its two play-outs has it. `again` is how often the second one
// confirms the first: more than that can't be expected of us.

#define _CRT_SECURE_NO_WARNINGS  // sscanf
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

#include "bitboard.h"
#include "mistake_cases.h"
#include "quiet.h"
#include "why_lost.h"

namespace {
using Line = std::vector<Move>;
Line tail(const Line& l) { return l.empty() ? l : Line(l.begin() + 1, l.end()); }
struct Count {
    int all = 0, right = 0;
    void add(bool ok) { ++all; right += ok; }
    std::string text() const { return std::to_string(right) + " of " + std::to_string(all) + (all ? " = " + std::to_string(int(100.0 * right / all + 0.5)) + "%" : ""); }
};
const char* CAUSES[] = {"ignored", "still lost", "took guarded", "can be taken", "not safe", "left guard", "blocked guard", "opened line", "left square", "opened way"};
}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    std::string file;
    int part = 0, parts = 1;
    bool show = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--part" && i + 1 < argc) std::sscanf(argv[++i], "%d/%d", &part, &parts);
        else if (a == "--show") show = true;
        else file = a;
    }
    std::vector<MistakeCase> cases = read_mistakes(file);
    if (parts > 1) { std::vector<MistakeCase> some; for (std::size_t i = 0; i < cases.size(); ++i) if (int(i % parts) == part) some.push_back(cases[i]); cases = some; }
    Count how, freeRight, howRight, howSame; Count either, again, passed[4], causeGivenLoss, real, tactic, loss, lossBig, same, cause, idea, ideaWorth;
    std::map<std::string, Count> causes;
    int allowed = 0, noCause = 0, unexplained = 0;
    for (const MistakeCase& c : cases) {
        const bool agrees = c.sfBefore - c.sfAfter >= 0.05;
        real.add(agrees);
        if (!c.tactic.empty()) {
            const bool mate = c.tactic == "after" ? c.sfAfter <= 0.02 : c.sfBefore >= 0.98;
            tactic.add(agrees && (mate || material_cost(c.before, c.sfBest, c.sfBad) >= 100));
            continue;
        }
        const auto l = agreed_loss(c.before, c.played, c.my, c.their, c.best, c.bad);
        if (l) {
            const int cost = material_cost(c.before, c.sfBest, c.sfBad);
            loss.add(cost >= 100);
            if (!c.sfBest2.empty()) {
                const bool second = material_cost(c.before, c.sfBest2, c.sfBad2) >= 100;
                either.add(cost >= 100 || second);
                if (cost >= 100) again.add(second);
            }
            lossBig.add(cost >= 100 && agrees);
            Line whole = l->line;
            if (!l->missed) whole.insert(whole.begin(), c.played);
            const Square ours = lost_piece(c.before, whole, !l->missed);
            const Square theirs = lost_piece(c.before, to_quiet_end(c.before, l->missed ? c.sfBest : c.sfBad), !l->missed);
            same.add(cost >= 100 && ours == theirs);
            if (l->missed) {
                const std::string why = why_free(c.before, l->line);
                // Stockfish takes the same thing, with the first move or later.
                if (why.empty()) { how.add(false); continue; }
                freeRight.add(cost >= 100 && is_taken(c.before, to_quiet_end(c.before, c.sfBest), l->line[0].to()));
                if (show) std::printf("FREE      %s | best %s | %s | %s\n", c.before.fen().c_str(), line_to_san(c.before, l->line).c_str(), l->won.c_str(), why.c_str());
                continue;
            }
            const std::string way = how_won(c.before, c.played, l->line);
            if (!way.empty()) {
                // Stockfish starts the same way, and there's the same pattern.
                const Line sfAnswer = to_quiet_end(c.after, tail(c.sfBad));
                const std::string sfWay = how_won(c.before, c.played, sfAnswer);
                howRight.add(cost >= 100 && !sfAnswer.empty() && l->line[0] == sfAnswer[0]);
                howSame.add(cost >= 100 && way == sfWay);
                if (show) std::printf("HOW       %s\n          %s\n", way.c_str(), sfWay.c_str());
            }
            ++allowed;
            const auto why = why_lost(c.before, c.played, l->line, c.pass);
            if (!why) { ++noCause; if (show) std::printf("NONE      %s | %s | %s | %s\n", c.before.fen().c_str(), line_to_san(c.before, {c.played}).c_str(), l->won.c_str(), line_to_san(c.after, l->line).c_str()); continue; }
            const Line sfAnswer = to_quiet_end(c.after, tail(c.sfBad));
            bool ok = cost >= 100 && is_taken(c.after, sfAnswer, why->piece);
            if (why->kind != LossCause::TOOK_GUARDED && why->kind != LossCause::CAN_BE_TAKEN) {
                const Board p = passed_position(c.before);
                const Line end = to_quiet_end(p, c.sfPass);
                const Square was = why->piece == c.played.to() ? c.played.from() : why->piece;
                const bool anyway = material_won(p, end, 0) >= 100 && is_taken(p, end, was);
                ok = ok && anyway == (why->kind == LossCause::IGNORED || why->kind == LossCause::STILL_LOST);
            }
            if (why->kind == LossCause::LEFT_SQUARE || why->kind == LossCause::OPENED_WAY) ok = ok && std::find(sfAnswer.begin(), sfAnswer.end(), l->line[0]) != sfAnswer.end();
            if (cost >= 100) causeGivenLoss.add(ok);
            cause.add(ok);
            causes[CAUSES[why->kind]].add(ok);
            if (show) std::printf("%-9s %s %s | %s | %s | %s | %s\n", CAUSES[why->kind], ok ? "ok " : "BAD", c.before.fen().c_str(), line_to_san(c.before, {c.played}).c_str(), l->won.c_str(), why->text.c_str(), line_to_san(c.after, l->line).c_str());
            if (show && !ok) std::printf("             sf %.2f>%.2f pass %.2f | bad: %s | pass: %s | we pass: %s\n", c.sfBefore, c.sfAfter, c.sfPassPoints, line_to_san(c.after, tail(c.sfBad)).c_str(), line_to_san(passed_position(c.before), c.sfPass).c_str(), c.pass.empty() ? "" : line_to_san(passed_position(c.before), c.pass.back()).c_str());
        } else if (c.idea) ideaWorth.add(c.sfWorth >= std::max(0.03, 0.35 * c.lost));
        else if (c.passing) {
            const bool hurts = c.sfBefore - c.sfAnswer >= 0.05;
            const double then = c.sfAnswerPassed < 0 ? 1 : c.sfAnswerPassed;
            const bool ok = c.passing == PassTest::THREAT ? hurts && c.sfBefore - then >= 0.05
                          : c.passing == PassTest::ALLOWED ? hurts && then - c.sfAnswer >= 0.05
                          : c.sfBefore - c.sfPassed >= 0.05 && c.sfPassed - c.sfAfter <= 0.03;
            passed[c.passing].add(ok);
            if (show) std::printf("PASSING   %s %s | %s | %s | sf %.2f>%.2f, answer %.2f, after a pass %.2f, pass %.2f\n", ok ? "ok " : "BAD", c.before.fen().c_str(), line_to_san(c.before, {c.played}).c_str(), c.text.c_str(), c.sfBefore, c.sfAfter, c.sfAnswer, c.sfAnswerPassed, c.sfPassed);
        } else ++unexplained;
    }
    std::printf("%zu mistakes; Stockfish calls it one too: %s\n", cases.size(), real.text().c_str());
    std::printf("tactic            %s\nloses something   %s (and a mistake: %s), the same piece %s\n", tactic.text().c_str(), loss.text().c_str(), lossBig.text().c_str(), same.text().c_str());
    std::printf("  by either play-out %s; Stockfish itself says it again %s\n", either.text().c_str(), again.text().c_str());
    std::printf("threat already     %s\nallowed            %s\nurgent             %s\n", passed[PassTest::THREAT].text().c_str(), passed[PassTest::ALLOWED].text().c_str(), passed[PassTest::URGENT].text().c_str());
    std::printf("idea costs enough %s\nunexplained       %d\n", ideaWorth.text().c_str(), unexplained);
    std::printf("causes: %d losses, %d without one; right %s; where the loss is real %s\n", allowed, noCause, cause.text().c_str(), causeGivenLoss.text().c_str());
    std::printf("missed: the piece was free %s, no reason %d\nhow it's won: starts the same %s, told the same %s\n", freeRight.text().c_str(), how.all, howRight.text().c_str(), howSame.text().c_str());
    for (const auto& [name, n] : causes) std::printf("  %-14s %s\n", name.c_str(), n.text().c_str());
}
