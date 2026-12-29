// Is it true why somebody is better (src/balance_story.h)? Takes positions from
// games between people, one of each, and asks Stockfish.
//
//   balance_check GAMES [--skip N] [--positions N] [--show] [--wrong] [--because] [--plan] [--threads N]
//
// --small only looks at positions where nothing big speaks for the better side:
// the small reason that is told then ("small"), or what the best line brings
// ("coming": is less left without it, there? and "coming side": is that side
// still better there?).
//
// --plan takes the line from a whole plan (plan.h), as the app does. Slower: else it's one search.
//
//   the side        is the side that the verdict says is better really better?
//                   (and is it equal, if it says so)
//   reason          with the imbalance off the board, is less left of the advantage?
//   only because    is the best move no longer good then?
//   use             does Stockfish's own play do something about the same imbalance?
//                   Compared with the imbalances that our line does nothing about.

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "balance_story.h"
#include "bitboard.h"
#include "movegen.h"
#include "notation.h"
#include "play_out.h"
#include "review.h"
#include "stockfish.h"

namespace {
constexpr int SF_NODES = 200000;
struct Count {
    int all = 0, right = 0;
    void add(bool ok) { ++all, right += ok; }
    std::string text() const { return std::to_string(all ? int(std::lround(100.0 * right / all)) : 0) + "% of " + std::to_string(all); }
};
double clipped(LineScore s) { return s.mateIn ? (s.mateIn > 0 ? 600 : -600) : std::clamp(s.cp, -600, 600); }
bool legal(const Board& b, Move m) {
    MoveList all;
    generate_legal_moves(b, all);
    return std::find(all.begin(), all.end(), m) != all.end();
}
}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    std::string file;
    std::size_t skip = 0, most = 100;
    int threads = 12;
    bool show = false, wrong = false, only = false, whole = false, little = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--skip") skip = std::strtoul(argv[++i], nullptr, 10);
        else if (a == "--positions") most = std::strtoul(argv[++i], nullptr, 10);
        else if (a == "--threads") threads = std::atoi(argv[++i]);
        else if (a == "--show") show = true;
        else if (a == "--wrong") wrong = true;
        else if (a == "--because") only = true;
        else if (a == "--plan") whole = true;
        else if (a == "--small") little = true;
        else file = a;
    }
    std::vector<std::string> games;
    std::ifstream in(file);
    for (std::string l; std::getline(in, l);) games.push_back(l);

    std::atomic<std::size_t> next{skip};
    std::mutex print;
    Count side, equal, because, useBest, useNext, useNot;
    std::map<std::string, Count> reasons;
    int positions = 0, told = 0, explained = 0, withUse = 0, looks = 0;
    double nodes = 0;
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t) pool.emplace_back([&] {
        Stockfish sf;
        TranspositionTable tt(32);
        for (std::size_t g; (g = next++) < std::min(games.size(), skip + most);) {
            std::istringstream s(games[g]);
            std::vector<std::string> moves;
            std::string w, error;
            for (int i = 0; s >> w; ++i) if (i >= 3) moves.push_back(w);
            std::mt19937 r(unsigned(g) * 7 + 3);
            const std::size_t ply = std::min<std::size_t>(12 + r() % 50, moves.size() - 5);
            Board b;
            bool ok = true;
            for (std::size_t i = 0; i < ply && ok; ++i) {
                const Move m = parse_san(b, moves[i], error);
                ok = !m.is_null();
                if (ok) b.make_move(m);
            }
            if (!ok || over(b)) continue;
            tt.clear();
            std::vector<PlanLine> best;
            if (whole) {
                PlanBuilder builder(b, b.side_to_move());
                while (!builder.done()) builder.answer(plan_lines(look(builder.position(), builder.nodes(), builder.line_count(), tt)));
                best = {{builder.plan().score, builder.plan().line}};
                tt.clear();
            } else best = plan_lines(look(b, 1500000, 1, tt));
            if (best.empty() || best[0].moves.empty()) continue;
            BalanceStudent student(b, best[0].moves, best[0].score);
            int count = 0;
            double used = 0;
            while (!student.done()) { ++count; used += student.nodes(); student.answer(plan_lines(look(student.position(), student.nodes(), 1, tt))); }
            const BalanceStory& story = student.result();
            if (story.verdict.empty()) continue;
            const bool tiny = std::any_of(story.reasons.begin(), story.reasons.end(), [](const BalanceStory::Reason& q) { return q.small; });
            if (little && !tiny && !story.coming) { const std::lock_guard lock(print); ++positions; continue; }

            const auto white = [&](const Board& at) {
                if (over(at)) return at.in_check() ? (at.side_to_move() == WHITE ? -600.0 : 600.0) : 0.0;
                const auto l = sf.look(at, SF_NODES);
                const double cp = l.empty() ? 0 : clipped(l[0].score);
                return at.side_to_move() == WHITE ? cp : -cp;
            };
            sf.forget();
            const std::vector<PlanLine> theirs = sf.look(b, 1000000);
            const double real = theirs.empty() ? 0 : (b.side_to_move() == WHITE ? 1 : -1) * clipped(theirs[0].score);
            const int cp = b.side_to_move() == WHITE ? best[0].score.cp : -best[0].score.cp;
            Board at = b;
            for (Move m : story.first) at.make_move(m);
            const double here = story.first.empty() ? real : white(at);
            std::string text;
            struct Judged { std::string kind; bool ok; };
            std::vector<Judged> judged;
            int because1 = -1;
            for (const BalanceStory::Reason& q : story.reasons) {
                const std::vector<Board> gone = without(at, q.what);
                const int sign = q.what.good == WHITE ? 1 : -1;
                text += "\n    " + std::string(q.what.good == b.side_to_move() ? "+ " : "- ") + q.what.name + " (" + std::to_string(int(q.what.worth)) + "; " + q.what.detail + ")" + (q.use.empty() ? "" : " -> " + q.use) + (q.because.empty() ? "" : " | " + q.because);
                if (!gone.empty() && q.what.kind != Imbalance::PAWNS) {
                    double after = 0;
                    for (const Board& o : gone) after += white(o) / double(gone.size());
                    judged.push_back({q.small ? "small" : imbalance_name(q.what.kind), sign * (here - after) > 0});
                    text += "  [" + std::to_string(int(sign * (here - after))) + "]";
                }
                if (!q.because.empty()) {
                    bool holds = true;
                    for (const Board& o : without(b, q.what)) {
                        const Move m = best[0].moves[0];
                        if (o.piece_on(m.from()) != b.piece_on(m.from()) || !legal(o, m)) continue;
                        Board after = o;
                        after.make_move(m);
                        const int us = b.side_to_move() == WHITE ? 1 : -1;
                        holds = holds && points_for_score(int(us * white(o))) - points_for_score(int(us * white(after))) >= 0.02;
                    }
                    because1 = holds;
                    text += holds ? "  [holds]" : "  [DOESN'T HOLD]";
                }
            }
            if (story.coming) {
                const Imbalance& c = story.coming->what;
                Board then = b;
                for (Move m : story.coming->after) then.make_move(m);
                const int sign = c.good == WHITE ? 1 : -1;
                // (The balance is counted when the exchange is over.)
                const double there = white(then);
                text += "\n    comes: " + c.name + " (" + std::to_string(int(c.worth)) + "; " + c.detail + ") after " + line_to_san(b, story.coming->after) + "  [side " + std::to_string(int(sign * there)) + "]";
                judged.push_back({"coming side", sign * there > 0});
                if (const std::vector<Board> gone = without(then, c); !gone.empty() && c.kind != Imbalance::PAWNS) {
                    double after = 0;
                    for (const Board& o : gone) after += white(o) / double(gone.size());
                    judged.push_back({"coming", sign * (there - after) > 0});
                    text += "  [" + std::to_string(int(sign * (there - after))) + "]";
                }
            }
            const std::lock_guard lock(print);
            ++positions, looks += count, nodes += used;
            told += int(story.reasons.size()), explained += story.explained;
            if (std::abs(cp) < 30) equal.add(std::abs(real) < 50);
            else side.add(cp * real > 0);
            bool bad = because1 == 0;
            for (const Judged& j : judged) reasons[j.kind].add(j.ok), reasons["all"].add(j.ok), bad = bad || !j.ok;
            if (because1 >= 0) because.add(because1 == 1);
            bool any = false;
            for (const BalanceStory::Reason& q : story.reasons) {
                if (!story.first.empty() || theirs.empty()) continue;
                const bool same = use_of(b, theirs[0].moves, q.what).when >= 0;
                (q.when == 0 ? useBest : q.when > 0 ? useNext : useNot).add(same);
                any = any || q.when >= 0;
            }
            withUse += any;
            if (show || (wrong && bad) || (only && because1 >= 0)) std::printf("\n%s  (%d, Stockfish %d)  %s\n  %s%s\n", b.fen().c_str(), cp, int(real), line_to_san(b, {best[0].moves.begin(), best[0].moves.begin() + std::min<std::size_t>(6, best[0].moves.size())}).c_str(), story.verdict.c_str(), text.c_str());
        }
    });
    for (std::thread& t : pool) t.join();
    std::printf("\n%d positions, %.1f looks and %.1f million nodes each; explained by the board: %d%%; %.1f reasons each; the line does something about one: %d%%\n", positions, double(looks) / positions, nodes / positions / 1e6, 100 * explained / positions, double(told) / positions, 100 * withUse / positions);
    std::printf("right side: %s; equal: %s\n", side.text().c_str(), equal.text().c_str());
    for (const auto& [kind, c] : reasons) std::printf("  reason %-22s %s\n", kind.c_str(), c.text().c_str());
    std::printf("only good because of it: %s\n", because.text().c_str());
    std::printf("Stockfish does something about the same: our best move does %s, our next %s, we do nothing %s\n", useBest.text().c_str(), useNext.text().c_str(), useNot.text().c_str());
}
