// Does the plan really do something about the labels that it's told with
// (src/label_links.h)? Takes positions from games between people, one of each,
// makes the whole plan, and lets Stockfish play on from the same position:
//
//   linked       "17. Nd4 attacks it": does Stockfish, in seven moves of each
//                side, do the same about that label, or anything about it?
//   not linked   for comparison: how often does it do something about a label
//                that our line does nothing about?
//
//   link_check GAMES [--skip N] [--positions N] [--threads N] [--show]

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
#include "board_study.h"
#include "label_links.h"
#include "plan_story.h"
#include "play_out.h"
#include "stockfish.h"

namespace {
constexpr int SF_PLAY = 100000, SF_PLIES = 14;
struct Count { int all = 0, same = 0, any = 0; };
}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    std::string file;
    std::size_t skip = 0, most = 60;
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
    int positions = 0, shown = 0, linked = 0;
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t)
        pool.emplace_back([&] {
            TranspositionTable tt(32);
            Stockfish sf;
            for (std::size_t k; (k = next++) < end;) {
                std::istringstream words(games[k]);
                std::string w, error;
                std::vector<std::string> moves;
                for (int i = 0; words >> w; ++i) if (i >= 3) moves.push_back(w);
                if (moves.size() < 30) continue;
                std::mt19937 random(unsigned(k) * 7 + 3);
                const std::size_t ply = std::min<std::size_t>(12 + random() % 50, moves.size() - 5);
                Board b;
                bool ok = true;
                for (std::size_t i = 0; i < ply && ok; ++i) {
                    const Move m = parse_san(b, moves[i], error);
                    if (m.is_null()) ok = false; else b.make_move(m);
                }
                if (!ok || over(b)) continue;
                tt.clear();
                PlanBuilder builder(b, b.side_to_move());
                while (!builder.done()) builder.answer(plan_lines(look(builder.position(), builder.nodes(), builder.line_count(), tt)));
                const GamePlan& plan = builder.plan();
                if (plan.over || plan.onlyLegal) continue;
                BoardStudent student(plan.start, BoardStudent::planned_moves(plan));
                while (!student.done()) student.answer(plan_lines(look(student.position(), student.nodes(), 1, tt)));
                const PlanStory story = tell_plan(plan, nullptr, &student.result());

                sf.forget();
                Board at = plan.start;
                std::vector<Move> play;
                while (int(play.size()) < SF_PLIES && !over(at)) {
                    const auto lines = sf.look(at, SF_PLAY);
                    if (lines.empty() || lines[0].moves.empty()) break;
                    play.push_back(lines[0].moves[0]);
                    at.make_move(play.back());
                }
                std::map<std::string, Count> here;
                const auto count = [&](const std::string& name, bool same, bool any) { Count& c = here[name]; ++c.all; c.same += same; c.any += any; };
                const auto does = [](const LabelLink& l) { return l.kind != LabelLink::NONE && l.kind != LabelLink::WAITS; };
                std::string text = "\n### " + plan.start.fen() + "\n" + (story.kind == PlanStory::PUZZLE ? "PUZZLE  " : "POSITIONAL  ") + "** " + story.title + "\n   " + story.because.text + "\n";
                int linksHere = 0;
                for (std::size_t i = 0; i < story.labels.size(); ++i) {
                    const BoardLabel& l = story.labels[i];
                    const LabelLink& link = story.links[i];
                    const LabelLink judge = link_label(plan.start, plan.side, play, l);
                    std::string verdict;
                    if (does(link)) {
                        const bool same = judge.kind == link.kind || (link.kind == LabelLink::USES && judge.kind == LabelLink::TAKES);
                        count("linked", same, does(judge));
                        count(link.moves.size() == 2 ? "  first step" : link.when == 0 ? "  by the best move" : "  later " + std::to_string(link.when), same, does(judge));
                        count(std::string("  it ") + link_name(link.kind), same, does(judge));
                        count(std::string("  label ") + label_name(l.kind), same, does(judge));
                        verdict = same ? "  [same]" : does(judge) ? "  [other: " + judge.text + "]" : "  [no]";
                    }
                    linksHere += !link.text.empty();
                    text += std::string("   ") + (l.good == plan.side ? "[+ " : "[- ") + label_name(l.kind) + " " + label_piece(plan.start, l) + "] " + (link.text.empty() ? "(" + l.here + ")" : "-> " + link.text) + verdict + "\n";
                }
                for (const PlanStory::Section& s : story.sections) for (const PlanStory::Part& p : s.parts) text += "     " + s.heading + ": " + p.tag + " " + p.text + "\n";
                for (const BoardLabel& l : student.result().labels) {
                    if (l.kind == BoardLabel::LOOSE || does(link_label(plan.start, plan.side, plan.line, l))) continue;
                    const LabelLink judge = link_label(plan.start, plan.side, play, l);
                    count("not linked", false, does(judge));
                    count(std::string("  not linked: ") + label_name(l.kind), false, does(judge));
                }
                text += "   " + line_to_san(plan.start, plan.line) + "\n   Stockfish: " + line_to_san(plan.start, play) + "\n";
                const std::lock_guard lock(writing);
                ++positions;
                shown += int(story.labels.size());
                linked += linksHere;
                for (const auto& [n, c] : here) { counts[n].all += c.all; counts[n].same += c.same; counts[n].any += c.any; }
                if (show) std::printf("%s", text.c_str());
            }
        });
    for (std::thread& t : pool) t.join();
    std::printf("\n%d positions, %.1f labels each, %.1f with a link\n%-34s %5s  same  anything\n", positions, double(shown) / positions, double(linked) / positions, "", "");
    for (const auto& [n, c] : counts) std::printf("%-34s %5d  %3.0f%%  %3.0f%%\n", n.c_str(), c.all, 100.0 * c.same / c.all, 100.0 * c.any / c.all);
}
