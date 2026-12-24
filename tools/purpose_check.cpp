// Measures what the ideas of a plan are worth (src/purpose.h): plays each
// position on without each of its ideas.
//
//   purpose_check FILE [--nodes N] [--threads N] [--from WEIGHT] [--positions N] [--skip N] [--out FILE]
//
// FILE was written by plan_lines (or plan_lines --suite). For each idea that the
// plan would tell, a line goes to OUT: position, kind, about, weight, if the
// stronger play (or the suite's best move, played out) had it, if the engine
// found that play's first move, worth in points, unavoidable, the place
// among the plan's ideas, the first move without it, the drop and the loss at once (see purpose.h),
// the idea's first move in the line (12: none), and how the text names it.

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "bitboard.h"
#include "notation.h"
#include "plan_cases.h"
#include "play_out.h"
#include "purpose.h"

int main(int argc, char** argv) {
    init_attack_tables();
    std::string file, outFile = "data/purpose.tsv";
    std::uint64_t nodes = WithoutIdea::NODES;
    int threads = std::max(1, int(std::thread::hardware_concurrency()) - 3);
    double from = IDEA_POSSIBLE;
    std::size_t most = 1000000, skip = 0;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--nodes" && i + 1 < argc) nodes = std::strtoull(argv[++i], nullptr, 10);
        else if (a == "--threads" && i + 1 < argc) threads = std::atoi(argv[++i]);
        else if (a == "--from" && i + 1 < argc) from = std::atof(argv[++i]);
        else if (a == "--positions" && i + 1 < argc) most = std::strtoull(argv[++i], nullptr, 10);
        else if (a == "--skip" && i + 1 < argc) skip = std::strtoull(argv[++i], nullptr, 10);
        else if (a == "--out" && i + 1 < argc) outFile = argv[++i];
        else file = a;
    }
    const std::vector<Case> cases = read_cases(file);
    const std::size_t end = std::min(cases.size(), skip + most);
    std::vector<std::string> text(cases.size());
    std::atomic<std::size_t> next{skip};
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t)
        pool.emplace_back([&] {
            TranspositionTable tt(32);
            for (std::size_t k; (k = next++) < end;) {
                const Case& c = cases[k];
                const std::vector<Idea> ideas = told_ideas(c, from), done = find_ideas(c.start, to_quiet_end(c.start, c.reference));
                for (std::size_t i = 0; i < ideas.size(); ++i) {
                    WithoutIdea w(c.start, ideas[i]);
                    tt.clear();
                    while (!w.done()) {
                        const std::vector<PlanLine> lines = plan_lines(look(w.position(), nodes, w.line_count(), tt));
                        w.answer(lines);
                    }
                    // Its first move in the line that is shown.
                    const std::vector<Move>& shown = c.played[0].moves;
                    int ply = 12;
                    for (int p = 0; p < int(shown.size()) && ply == 12; p += 2)
                        if (std::find(ideas[i].moves.begin(), ideas[i].moves.end(), shown[p]) != ideas[i].moves.end()) ply = p;
                    char line[600];
                    std::snprintf(line, sizeof line, "%s\t%s\t%llx\t%.3f\t%d\t%d\t%.4f\t%d\t%zu\t%s\t%.4f\t%.4f\t%d\t%s\n", c.id.c_str(), idea_name(ideas[i].kind), (unsigned long long)ideas[i].about,
                                  ideas[i].weight, among(done, ideas[i]), c.played[0].moves[0] == c.reference[0], w.worth(), w.unavoidable(), i,
                                  w.line().empty() ? "-" : line_to_san(c.start, {w.line()[0]}).c_str(), w.drop(), w.at_once(), ply, ideas[i].goal.c_str());
                    text[k] += line;
                }
            }
        });
    for (std::thread& t : pool) t.join();
    std::ofstream out(outFile, std::ios::binary);
    out << "position\tidea\tabout\tweight\ttrue\tfound\tworth\tunavoidable\tplace\tinstead\tdrop\tonce\tply\tgoal\n";
    for (const std::string& t : text) out << t;
    std::printf("%zu positions\n", end - std::min(end, skip));
}
