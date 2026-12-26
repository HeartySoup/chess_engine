// Does the Plan tab tell the truth (src/plan_story.h)? Takes positions from
// games between people, one of each, makes the plan as the app does, and asks
// Stockfish:
//
//   one move stands out   it has the same best move, and the next best is worse
//                         by at least 0.05 points (about half a pawn)
//   something to win      its own line wins at least a pawn as well
//   a target (theme.h)    its own play from there goes for it, more than chance
//   an idea (plan.h)      its own play carries it out
//   a threat, first       doing nothing would cost at least 0.1 points, or
//                         about a pawn
//
//   story_check GAMES [--skip N] [--positions N] [--threads N] [--show]

#include <atomic>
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

#include "bitboard.h"
#include "play_out.h"
#include "plan_story.h"
#include "review.h"
#include "stockfish.h"
#include "words.h"

namespace {
constexpr int SF_LOOK = 1000000, SF_PLAY = 300000;
// (Its scores are about twice ours.)
double points(LineScore s) { return s.mateIn ? (s.mateIn > 0 ? 1.0 : 0.0) : points_for_score(s.cp / 2); }

// Stockfish plays the position out, looking anew at every move.
std::vector<Move> played_by(Stockfish& sf, const Board& start, Move first) {
    std::vector<Move> line;
    Board b = start;
    if (!first.is_null()) { line.push_back(first); b.make_move(first); }
    while (int(line.size()) < PLIES && !over(b)) {
        const auto lines = sf.look(b, SF_PLAY);
        if (lines.empty() || lines[0].moves.empty()) break;
        line.push_back(lines[0].moves[0]);
        b.make_move(line.back());
    }
    return line;
}
struct Count { int all = 0, right = 0; };
}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    std::string file;
    std::size_t skip = 0, most = 100;
    int threads = 12;
    bool show = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--skip" && i + 1 < argc) skip = std::strtoull(argv[++i], nullptr, 10);
        else if (a == "--positions" && i + 1 < argc) most = std::strtoull(argv[++i], nullptr, 10);
        else if (a == "--threads" && i + 1 < argc) threads = std::atoi(argv[++i]);
        else if (a == "--show") show = true;
        else file = a;
    }
    std::vector<std::string> games;
    std::ifstream in(file);
    for (std::string l; std::getline(in, l);) games.push_back(l);
    std::atomic<std::size_t> next{skip};
    const std::size_t end = std::min(games.size(), skip + most);
    std::mutex writing;
    std::map<std::string, Count> counts;
    int positions = 0;
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t)
        pool.emplace_back([&] {
            TranspositionTable tt(32);
            Stockfish sf;
            for (std::size_t k; (k = next++) < end;) {
                std::istringstream words(games[k]);
                std::string w;
                std::vector<std::string> moves;
                for (int i = 0; words >> w; ++i) if (i >= 3) moves.push_back(w);
                if (moves.size() < 30) continue;
                std::mt19937 random(unsigned(k) + 1);
                const std::size_t ply = std::min<std::size_t>(12 + random() % 50, moves.size() - 5);
                Board b;
                std::string error;
                bool ok = true;
                for (std::size_t i = 0; i < ply && ok; ++i) {
                    const Move m = parse_san(b, moves[i], error);
                    if (m.is_null()) ok = false; else b.make_move(m);
                }
                if (!ok || over(b)) continue;
                tt.clear();
                sf.forget();
                Board before = b;
                before.undo_move();
                PlanBuilder p(b, b.side_to_move(), before, b.last_move());
                while (!p.done()) p.answer(plan_lines(look(p.position(), p.nodes(), p.line_count(), tt)));
                const GamePlan& plan = p.plan();
                if (plan.over) continue;
                Commentary why;
                if (!plan.puzzle) {
                    Commentator c(plan.start, plan.line);
                    while (!c.done()) c.answer(plan_lines(look(c.position(), c.nodes(), c.line_count(), tt)));
                    why = c.result();
                }
                const PlanStory story = tell_plan(plan, &why);
                const auto best = sf.look(b, SF_LOOK, 2);
                if (best.empty() || best[0].moves.empty()) continue;

                std::string kind;
                bool right = false;
                int others = 0, othersToo = 0;  // the other targets on the board: how often it goes for those
                if (plan.onlyLegal) { kind = "only legal move"; right = true; }
                else if (plan.puzzle) {
                    kind = "one move stands out";
                    right = best[0].moves[0] == plan.line[0] && (best.size() < 2 || best[0].score.mateIn > 0 || points(best[0].score) - points(best[1].score) >= 0.05);
                } else if (story.kind == PlanStory::PUZZLE) {
                    kind = "something to win";
                    // (Its line after our move: another one may be about as good.)
                    Board a = b;
                    a.make_move(plan.line[0]);
                    std::vector<Move> line = {plan.line[0]};
                    if (const auto after = sf.look(a, SF_LOOK); !after.empty()) line.insert(line.end(), after[0].moves.begin(), after[0].moves.end());
                    if (line.size() > 11) line.resize(11);
                    right = material_won(b, to_quiet_end(b, line), 0) >= 100;
                } else {
                    const Theme* theme = story.about == PlanStory::TARGET ? &plan.themes[0] : nullptr;
                    // Both its own choice and its play after our move: several moves are fine here.
                    const std::vector<Move> own = played_by(sf, b, Move()), ours = played_by(sf, b, plan.line[0]);
                    if (theme) {
                        kind = std::string("target: ") + theme_name(theme->kind);
                        for (const auto& line : {own, ours}) { const Service s = service(*theme, b, line); right |= s.goes_for && s.early > s.chance * 1.3; }
                        for (std::size_t i = 1; i < plan.themes.size(); ++i) {
                            bool too = false;
                            for (const auto& line : {own, ours}) { const Service s = service(plan.themes[i], b, line); too |= s.goes_for && s.early > s.chance * 1.3; }
                            ++others; othersToo += too;
                        }
                    } else {
                        const auto does = [&](const Idea& idea) {
                            for (const auto& line : {own, ours})
                                for (const Idea& i : find_ideas(b, line)) if (same_idea(i, idea)) return true;
                            return false;
                        };
                        // The idea is the title, or told as the plan after that.
                        const bool idea = plan.purpose >= 0 && plan.ideas[plan.purpose].kind != IdeaKind::WIN_MATERIAL;
                        const bool ideaRight = idea && does(plan.ideas[plan.purpose]);
                        if (story.about == PlanStory::IDEA) { kind = "idea"; right = ideaRight; }
                        else if (story.about == PlanStory::THREAT) {
                            // Passing has to cost it something.
                            kind = b.in_check() ? "first: check" : "first: threat";
                            right = b.in_check();
                            if (!right) {
                                Board passed = b;
                                passed.make_null_move();
                                Board fresh;
                                fresh.set_fen(passed.fen());
                                if (const auto then = sf.look(fresh, SF_LOOK); !then.empty()) {
                                    const LineScore now = best[0].score, later = then[0].score;
                                    right = points(now) - (1 - points(later)) >= 0.1 || later.mateIn > 0 || (!now.mateIn && !later.mateIn && now.cp + later.cp >= 200);
                                }
                            }
                        } else { kind = story.about == PlanStory::EXCHANGE ? "first: exchange" : "no plan"; right = false; }
                        std::lock_guard lock(writing);
                        if (idea) { ++counts["(any idea told)"].all; counts["(any idea told)"].right += ideaRight; }
                        else {
                            int listed = 0;
                            bool any = false;
                            for (const Idea& i : plan.ideas)
                                if (listed < 2 && i.kind != IdeaKind::WIN_MATERIAL && i.inPlayed >= 0.375 && plan.played.size() >= 5) { ++listed; any |= does(i); }
                            if (listed) { ++counts["(what came up most: one of them)"].all; counts["(what came up most: one of them)"].right += any; }
                            else ++counts["(no idea at all)"].all;
                        }
                    }
                }
                std::lock_guard lock(writing);
                ++positions;
                ++counts[kind].all;
                counts[kind].right += right;
                if (const auto colon = kind.find(':'); colon != std::string::npos) { ++counts["all " + kind.substr(0, colon)].all; counts["all " + kind.substr(0, colon)].right += right; }
                if (others) { counts["(by chance: another target)"].all += others; counts["(by chance: another target)"].right += othersToo; }
                if (show) std::printf("%s  %s  [%s] %s  %s  sf %s\n", right ? "right" : "WRONG", b.fen().c_str(), kind.c_str(), story.title.c_str(), line_to_san(b, plan.line).c_str(), line_to_san(b, best[0].moves).c_str());
            }
        });
    for (std::thread& t : pool) t.join();
    std::printf("\n%d positions\n", positions);
    for (const auto& [name, c] : counts) std::printf("  %-34s %4d (%2.0f%%)  right %3.0f%%\n", name.c_str(), c.all, 100.0 * c.all / positions, 100.0 * c.right / c.all);
}
