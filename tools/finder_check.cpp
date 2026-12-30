// Do the questions of src/finder.h find good moves, and is what it says about
// the other candidates right?
//
//   finder_check POSITIONS fit LEARN UNTIL [WEIGHTS]     how much each question counts: learned on games
//                                                        before LEARN, tried on those up to UNTIL
//   finder_check POSITIONS judge FROM UNTIL COUNT        our engine compares the candidates, and Stockfish
//                                                        judges what it says about them
// POSITIONS: see tools/pattern_study.cpp.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <random>
#include <sstream>
#include <thread>

#include "bitboard.h"
#include "finder.h"
#include "line_words.h"
#include "notation.h"
#include "play_out.h"
#include "stockfish.h"
#include "tt.h"

namespace {
struct Row { int game = 0; Board b; std::vector<Move> line; };
std::vector<Row> load(const char* file, int from, int until) {
    std::vector<Row> all;
    std::ifstream in(file);
    for (std::string l, g, cp, fen, w; std::getline(in, l);) {
        std::stringstream s(l);
        std::getline(s, g, '\t'), std::getline(s, cp, '\t'), std::getline(s, fen, '\t');
        Row r;
        r.game = std::atoi(g.c_str());
        if (r.game < from || r.game >= until || !r.b.set_fen(fen)) continue;
        Board at = r.b;
        while (s >> w) { const Move m = parse_uci(at, w); if (m.is_null()) break; r.line.push_back(m), at.make_move(m); }
        if (!r.line.empty() && !r.line[0].is_capture() && !r.line[0].is_promotion() && !r.b.in_check()) all.push_back(std::move(r));
    }
    return all;
}
template <class F> void parallel(std::size_t n, int threads, F f) {
    std::atomic<std::size_t> next{0};
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t) pool.emplace_back([&, t] { for (std::size_t i; (i = next++) < n;) f(i, t); });
    for (auto& t : pool) t.join();
}

void fit(const char* file, int learn, int until, const char* out) {
    const std::vector<Row> rows = load(file, 0, until);
    struct Case { int game = 0, best = -1; std::vector<std::vector<Hint::Kind>> moves; };
    std::vector<Case> cases(rows.size());
    parallel(rows.size(), 8, [&](std::size_t i, int) {
        cases[i].game = rows[i].game;
        for (Candidate& c : candidates(rows[i].b)) { if (c.move == rows[i].line[0]) cases[i].best = int(cases[i].moves.size()); cases[i].moves.push_back(std::move(c.kinds)); }
    });
    std::erase_if(cases, [](const Case& c) { return c.best < 0 || c.moves.size() < 4; });
    constexpr int K = Hint::COUNT, T = 8;
    std::vector<double> w(K), m1(K), m2(K);
    for (int it = 1; it <= 200; ++it) {
        std::vector<std::vector<double>> g(T, std::vector<double>(K));
        std::vector<double> n(T);
        parallel(T, T, [&](std::size_t t, int) {
            for (std::size_t i = t; i < cases.size(); i += T) {
                const Case& c = cases[i];
                if (c.game >= learn) continue;
                std::vector<double> p;
                double z = 0;
                for (const auto& x : c.moves) { double s = 0; for (auto k : x) s += w[k]; p.push_back(std::exp(s)), z += p.back(); }
                for (std::size_t a = 0; a < p.size(); ++a) for (auto k : c.moves[a]) g[t][k] += (int(a) == c.best) - p[a] / z;
                ++n[t];
            }
        });
        double all = 0;
        for (double x : n) all += x;
        for (int k = 0; k < K; ++k) {
            double s = 0;
            for (const auto& x : g) s += x[k];
            s = s / all - 0.0005 * w[k];
            m1[k] = 0.9 * m1[k] + 0.1 * s, m2[k] = 0.99 * m2[k] + 0.01 * s * s;
            w[k] += 0.06 * (m1[k] / (1 - std::pow(0.9, it))) / (std::sqrt(m2[k] / (1 - std::pow(0.99, it))) + 1e-8);
        }
    }
    double n = 0, one = 0, three = 0, chance = 0, chance3 = 0;
    std::vector<double> can(K), has(K), usual(K);
    for (const Case& c : cases) {
        std::vector<double> share(K), s;
        for (const auto& x : c.moves) { double y = 0; for (auto k : x) y += w[k], share[k] += 1.0 / double(c.moves.size()); s.push_back(y); }
        for (int k = 0; k < K; ++k) if (share[k] > 0 && share[k] < 1) ++can[k], usual[k] += share[k], has[k] += std::count(c.moves[c.best].begin(), c.moves[c.best].end(), Hint::Kind(k)) > 0;
        if (c.game < learn) continue;
        double above = 0, same = 0;
        for (std::size_t a = 0; a < s.size(); ++a) if (int(a) != c.best) above += s[a] > s[c.best] + 1e-9, same += std::abs(s[a] - s[c.best]) <= 1e-9;
        ++n, one += above == 0 ? 1 / (1 + same) : 0, three += above >= 3 ? 0 : std::min(1.0, (3 - above) / (1 + same)), chance += 1.0 / double(s.size()), chance3 += 3.0 / double(std::max<std::size_t>(3, s.size()));
    }
    std::printf("%zu choices. In the %.0f from other games the best move comes first in %.1f%% (chance %.1f), among three in %.1f%% (%.1f)\n", cases.size(), n, 100 * one / n, 100 * chance / n, 100 * three / n, 100 * chance3 / n);
    std::vector<int> order(K);
    for (int k = 0; k < K; ++k) order[k] = k;
    std::sort(order.begin(), order.end(), [&](int a, int b) { return w[a] > w[b]; });
    for (int k : order) std::printf("  %-14s weight %+.2f   the best move %4.1f%%, chance %4.1f%% (x%.1f), possible in %4.1f%%\n", hint_name(Hint::Kind(k)), w[k], 100 * has[k] / can[k], 100 * usual[k] / can[k], has[k] / usual[k], 100 * can[k] / double(cases.size()));
    if (out) { std::ofstream f(out); for (int k = 0; k < K; ++k) { char t[80]; std::snprintf(t, sizeof t, "%.2f,  // %s\n", w[k], hint_name(Hint::Kind(k))); f << t; } }
}

void judge(const char* file, int from, int until, int most) {
    std::vector<Row> rows = load(file, from, until);
    std::shuffle(rows.begin(), rows.end(), std::mt19937(11));
    if (int(rows.size()) > most) rows.resize(most);
    std::mutex lock;
    int n = 0, inList = 0, told[4] = {}, right[4] = {}, later = 0, laterGood = 0;
    double loss[4] = {};
    parallel(rows.size(), 11, [&](std::size_t i, int) {
        static thread_local TranspositionTable tt(64);
        static thread_local Stockfish sf;
        const Row& r = rows[i];
        Finder f(r.b, r.line);
        tt.clear();
        while (!f.done()) f.answer(plan_lines(look(f.position(), f.nodes(), 1, tt)));
        if (!f.result()) return;
        sf.forget();
        const auto worth = [&](Move m) { const auto l = sf.look(played(r.b, {m}), 700000); return l.empty() ? 0.5 : 1 - points(l[0].score); };
        const double best = worth(r.line[0]);
        std::vector<double> cost;
        for (const Rival& x : f.result()->rivals) cost.push_back(best - worth(x.idea.move));
        std::lock_guard<std::mutex> hold(lock);
        ++n, inList += f.result()->rank < Finder::LOOKED_AT;
        for (std::size_t k = 0; k < cost.size(); ++k) {
            const Rival& x = f.result()->rivals[k];
            const bool ok = x.verdict == Rival::AS_GOOD ? cost[k] < 0.05 : x.verdict == Rival::LESS ? cost[k] > -0.02 && cost[k] < 0.1 : cost[k] >= 0.025;
            ++told[x.verdict], right[x.verdict] += ok, loss[x.verdict] += cost[k];
            later += x.comesLater, laterGood += x.comesLater && x.verdict == Rival::AS_GOOD;
            if (!ok) std::printf("%s  best %s, %s called %d (cost %.3f, lost %d), Stockfish: cost %.3f\n", r.b.fen().c_str(), line_to_san(r.b, {r.line[0]}).c_str(), line_to_san(r.b, {x.idea.move}).c_str(), x.verdict, x.cost, x.lost, cost[k]);
        }
    });
    std::printf("%d positions, the best move among the first three in %.0f%%\n", n, 100.0 * inList / n);
    const char* names[] = {"about as good", "a bit less", "loses something", "clearly worse"};
    for (int v = 0; v < 4; ++v) std::printf("  called %-16s %4d times, Stockfish agrees %3.0f%%, it costs %.3f points on average\n", names[v], told[v], 100.0 * right[v] / std::max(1, told[v]), loss[v] / std::max(1, told[v]));
    std::printf("  %d of the rivals come later in the best line, %d of them as good at once\n", later, laterGood);
}
}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    const std::string mode = argc > 2 ? argv[2] : "";
    if (mode == "fit" && argc > 4) return fit(argv[1], std::atoi(argv[3]), std::atoi(argv[4]), argc > 5 ? argv[5] : nullptr), 0;
    if (mode == "judge" && argc > 5) return judge(argv[1], std::atoi(argv[3]), std::atoi(argv[4]), std::atoi(argv[5])), 0;
    std::printf("finder_check POSITIONS fit LEARN UNTIL [WEIGHTS] | judge FROM UNTIL COUNT\n");
    return 1;
}
